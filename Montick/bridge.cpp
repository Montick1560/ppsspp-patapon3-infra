#include "hle/psp_hle.h"
#include "hle/psp_hle_np.h"
#include "hle/psp_hle_net.h"
#include "hle/psp_hle_inet.h"
#include "net/guest_callbacks.h"
#include "net/infra_client.h"
#include "p3_presence_text.h"
#include <chrono>
#include <mutex>
#include <cstdlib>
#include <cstring>
#include <map>

uint32_t PSP_MEM_SIZE;
static uint32_t arena;
static AdhocConfig config;
static std::map<std::string, HleFunc> imports;
static auto &queue = *new GuestCallQueue;
static thread_local std::vector<uint8_t> staging;
static thread_local uint32_t target;

void psp_print_host_backtrace(const char *) {}
const AdhocConfig &psp_net_config() { return config; }
void psp_hle_register(const char *name, HleFunc fn) { imports[name] = fn; }
uint32_t psp_alloc_kernel_memory(uint32_t bytes) { return bytes <= 0x40000 ? arena : 0; }

uint8_t *stage_slot(uint32_t a) {
	target = a;
	staging.assign(0x8000, 0);
	return staging.data();
}
void guest_callbacks_post(uint8_t *, GuestCall call) {
	if (target && (call.a[4] == target || call.a[5] == target)) {
		call.buf = std::move(staging);
		target = 0;
	}
	queue.push(call);
}
#ifdef __ANDROID__
#define API extern "C"
#define Start MontickStart
#define Invoke MontickInvoke
#define Poll MontickPoll
#else
#define API extern "C" __declspec(dllexport)
#endif
namespace {
struct LobbyStatus {
	std::mutex lock;
	nlohmann::json value;
	bool incognito = false;
};

// Match the lifetime of the process-wide infrastructure client.
LobbyStatus &lobby() {
	static auto *state = new LobbyStatus;
	return *state;
}

void updateStatus(const uint8_t *ram) {
	using Clock = std::chrono::steady_clock;
	static Clock::time_point next;
	auto now = Clock::now();
	if (now < next || !ram || PSP_MEM_SIZE < 0x02000000)
		return;
	next = now + std::chrono::milliseconds(500);
	np2::Party party{};
	auto status = p3_online_status_from_ram(ram, psp_np2_party(&party) && party.vs);
	if (status.is_null())
		status = nlohmann::json::object();  // Clear stale data on the server.
	if (lobby().incognito)
		status["incognito"] = true;
	std::lock_guard<std::mutex> guard(lobby().lock);
	lobby().value = std::move(status);
}
}

#include "chat.inl"

API void MontickProfile(const char *name, const char *identity, const char *server, int incognito) {
	// The MinGW DLL can have a different CRT environment from the MSVC host.
#ifdef _WIN32
	if (identity && *identity)
		_putenv_s("PSPRECOMP_ONLINE_IDENT_FILE", identity);
	if (server && *server)
		_putenv_s("PSPRECOMP_INFRA_SERVER", server);
	_putenv_s("PSPRECOMP_INFRA_DIRECT", "0");
	_putenv_s("PSPRECOMP_P3_EIGHT", "0");
	_putenv_s("PSPRECOMP_ADHOC_NICK", name);
#else
	setenv("PSPRECOMP_ADHOC_NICK", name, 1);
#endif
	lobby().incognito = incognito != 0;
}

API void Start(uint32_t bytes, uint32_t base, const uint8_t *mac) {
	PSP_MEM_SIZE = bytes;
	// Network workers only copy a snapshot, never the emulated memory.
	infra::set_status_source([] {
		std::lock_guard<std::mutex> guard(lobby().lock);
		return lobby().value;
	});
	arena = base;
	memcpy(config.mac.data(), mac, 6);
	config.machine_hash = "ppsspp-private";
	psp_hle_register_np();
	psp_hle_register_np_matching2();
	psp_hle_register_inet();
	std::lock_guard<std::mutex> guard(chatMutex);
	chatReady = true;
}
API int Invoke(const char *name, uint32_t nid, uint8_t *ram, uint32_t *regs) {
	auto it = imports.find(name);
	if (it == imports.end()) {
		char key[32];
		snprintf(key, sizeof(key), "NID_0x%08X", nid);
		it = imports.find(key);
	}
	if (it == imports.end())
		return 0;
	recomp_context ctx;
	for (int i = 0; i < 32; i++)
		ctx.r[i] = regs[i];
	it->second(ram, &ctx);
	regs[2] = ctx.r[2];
	return 1;
}
API uint32_t Poll(uint8_t *ram, uint32_t *args) {
	updateStatus(ram);
	GuestCall c;
	if (!queue.size() || !queue.pop(&c, 0))
		return 0;
	if (!c.buf.empty()) {
		auto inArena = [](uint32_t a) { return a >= arena && a - arena <= 0x38000 && !((a - arena) % 0x8000); };
		uint32_t a = inArena(c.a[4]) ? c.a[4] : c.a[5];
		if (!inArena(a) || c.buf.size() != 0x8000)
			return 0;
		memcpy(ram + (a & 0x07ffffff), c.buf.data(), c.buf.size());
	}
	memcpy(args, c.a, sizeof(c.a));
	return c.fn;
}

void montick_drain_matching();
API void MontickReset() {
	ResetChat();
	montick_drain_matching();
	recomp_context ctx{};
	imports.at("sceNetInetTerm")(nullptr, &ctx);
	GuestCall stale;
	while (queue.size())
		queue.pop(&stale, 0);
	arena = 0;
	std::lock_guard<std::mutex> guard(lobby().lock);
	lobby().value = nlohmann::json::object();
}
