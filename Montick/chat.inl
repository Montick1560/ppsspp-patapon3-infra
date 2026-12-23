#include "net/online_ident.h"
#include <condition_variable>
#include <algorithm>

namespace {
using Json = nlohmann::json;
using ChatLineFn = void (*)(void *, const char *, int64_t);

// A draft belongs to one membership, even across reconnects and game restarts.
std::atomic<int> nextRoomToken{1};

struct InfraChat {
	std::mutex mu;
	std::condition_variable cv;
	std::thread worker;
	bool stop = false, online = false;
	int revision = 1, received = 0;
	uint64_t room = 0;
	int roomToken = 0;
	void SetRoom(uint64_t id) {
		if (id != room) {
			roomToken = id ? nextRoomToken.fetch_add(1) : 0;
			room = id;
		}
	}
	std::string status = "Connecting...", pending;
	uint64_t destination = 0;
	Json history[2] = {Json::array(), Json::array()};

	void Send(infra::Client &client, uint64_t target, const std::string &text) {
		client.request({{"op", "chat_send"}, {"channel", target ? "room" : "global"}, {"text", text}}, [this](const Json &reply) {
			if (reply.value("ok", Json()) != true) {
				std::lock_guard<std::mutex> guard(mu);
				status = reply.value("error", Json()) == 0x80550DB0u ? "Wait before sending again" : "Message not sent";
				++revision;
			}
		}, 4000);
	}

	void History(infra::Client &client) {
		client.request({{"op", "chat_history"}}, [this](const Json &reply) {
			if (reply.value("ok", Json()) != true || !reply.contains("global") || !reply["global"].is_array() ||
				!reply.contains("room") || !reply["room"].is_array())
				return;
			std::lock_guard<std::mutex> guard(mu);
			auto id = reply.value("room_id", Json());
			uint64_t next = id.is_number_unsigned() ? id.get<uint64_t>() : 0;
			if (next != room || history[0] != reply["global"] || history[1] != reply["room"]) {
				SetRoom(next);
				history[0] = reply["global"];
				history[1] = room ? reply["room"] : Json::array();
				++revision;
			}
		}, 4000);
	}

	// Check membership again before sending a draft to a room.
	void CheckRoom(infra::Client &client, uint64_t target, std::string text) {
		client.request({{"op", "rooms"}}, [this, &client, target, text](const Json &reply) {
			if (reply.value("ok", Json()) != true) {
				if (target) {
					std::lock_guard<std::mutex> guard(mu);
					status = "Message not sent";
					++revision;
				}
				return;
			}
			auto id = reply.value("my_room", Json());
			uint64_t next = id.is_number_unsigned() ? id.get<uint64_t>() : 0;
			bool changed;
			{
				std::lock_guard<std::mutex> guard(mu);
				if (stop)
					return;
				changed = next != room;
				if (changed) {
					SetRoom(next);
					history[1].clear();
					++revision;
				}
				if (target && target != next) {
					status = "Room changed - message not sent";
					++revision;
				}
			}
			if (changed)
				History(client);
			if (target && target == next)
				Send(client, target, text);
		}, 4000);
	}

	void Run() {
		infra::Client::Options options;
		options.chat = true;
		options.link_report_ms = 0;
		infra::Client client(infra::parse_address(getenv("PSPRECOMP_INFRA_SERVER")), options);
		auto fields = infra::chat_login_fields(infra::to_hex(config.mac.data(), config.mac.size()), getenv("PSPRECOMP_INFRA_INVITE"));
		fields["ident"] = online_ident_for(psp_online_ident(config.machine_hash), infra::to_string(client.address()));
		client.on_event([this](const Json &event) {
			if (!event.is_object() || event.value("ev", Json()) != "chat")
				return;
			std::lock_guard<std::mutex> guard(mu);
			bool local = event.value("channel", Json()) == "room";
			if (local && (!room || event.value("room_id", Json()) != room))
				return;
			auto &lines = history[local];
			lines.push_back(event);
			if (lines.size() > 50)
				lines.erase(lines.begin());
			++received;
			++revision;
		});
		std::unique_lock<std::mutex> lock(mu);
		while (!stop) {
			bool initial = !client.connected();
			if (initial) {
				online = false;
				SetRoom(0);
				history[1].clear();
				pending.clear();
				status = "Connecting...";
				++revision;
				lock.unlock();
				bool ok = client.connect(psp_np_online_id(), 4000, fields);
				lock.lock();
				if (!ok) {
					status = client.chat_unsupported() ? "Chat unsupported" : "Offline - retrying";
					++revision;
					cv.wait_for(lock, std::chrono::seconds(8), [this] { return stop; });
					continue;
				}
				online = true;
				status.clear();
				++revision;
			}
			if (stop)
				break;
			auto text = std::move(pending);
			pending.clear();
			auto target = text.empty() ? 0 : destination;
			lock.unlock();
			if (initial)
				History(client);
			else if (text.empty() || target)
				CheckRoom(client, target, std::move(text));
			else
				Send(client, 0, text);
			lock.lock();
			cv.wait_for(lock, std::chrono::seconds(4), [this] { return stop || !pending.empty(); });
		}
		lock.unlock();
		client.disconnect();
	}

	~InfraChat() {
		{
			std::lock_guard<std::mutex> guard(mu);
			stop = true;
		}
		cv.notify_one();
		if (worker.joinable())
			worker.join();
	}
};

std::mutex chatMutex;
InfraChat *chat;
bool chatReady;

void ResetChat() {
	InfraChat *old;
	{
		std::lock_guard<std::mutex> guard(chatMutex);
		chatReady = false;
		old = chat;
		chat = nullptr;
	}
	delete old;
}
}

// A null sink polls counters without copying messages or starting a session.
API void MontickChat(int local, const char *text, ChatLineFn sink, void *context, int *state) {
	std::lock_guard<std::mutex> guard(chatMutex);
	if (!chatReady || (!chat && !sink && !text))
		return;
	if (!chat) {
		chat = new InfraChat;
		chat->worker = std::thread(&InfraChat::Run, chat);
	}
	auto &c = *chat;
	std::lock_guard<std::mutex> lock(c.mu);
	bool accepted = !text;
	if (text && *text) {
		auto length = std::count_if(text, text + strlen(text), [](unsigned char ch) { return (ch & 0xc0) != 0x80; });
		if (length > 120) {
			c.status = "Maximum 120 characters";
		} else if (!c.online) {
			c.status = "Offline - message not sent";
		} else if (local && !c.room) {
			c.status = "Join a room first";
		} else if (local && local != c.roomToken) {
			c.status = "Room changed - message not sent";
		} else if (!c.pending.empty()) {
			c.status = "Wait before sending again";
		} else {
			c.status.clear();
			accepted = true;
			c.pending = text;
			c.destination = local ? c.room : 0;
			c.cv.notify_one();
		}
		++c.revision;
	}
	state[0] = accepted ? c.revision : -1;
	state[1] = c.received;
	state[2] = c.roomToken;
	if (!sink)
		return;
	for (const auto &entry : c.history[local != 0]) {
		if (!entry.is_object() || !entry.value("from", Json()).is_string() || !entry.value("text", Json()).is_string())
			continue;
		auto line = entry["from"].get<std::string>() + ": " + entry["text"].get<std::string>();
		auto t = entry.value("t", Json());
		sink(context, line.c_str(), t.is_number_integer() ? t.get<int64_t>() : 0);
	}
	if (!c.status.empty())
		sink(context, c.status.c_str(), time(nullptr));
	else if (local && !c.room)
		sink(context, "Join a room first", time(nullptr));
}
