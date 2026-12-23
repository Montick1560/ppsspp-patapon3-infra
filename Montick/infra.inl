extern u32_le __CreateHLELoop(u32_le *, const char *, const char *, const char *);
#include "Core/HLE/sceNp2.h"
#include "Core/HLE/sceKernelMemory.h"
#include "Core/ELF/ParamSFO.h"
#include "chat.h"
#ifdef MONTICK_ANDROID
extern "C" void MontickChat(int, const char *, Montick::LineFn, void *, int *);
extern "C" void MontickProfile(const char *, const char *, const char *, int);
extern "C" void MontickReset();
extern "C" void MontickStart(u32, u32, const u8 *);
extern "C" int MontickInvoke(const char *, u32, u8 *, u32 *);
extern "C" u32 MontickPoll(u8 *, u32 *);
#else
#include <windows.h>
#endif
#include <map>
#include <deque>

namespace Montick {
using InitFn = void (*)(u32, u32, const u8 *);
using InvokeFn = int (*)(const char *, u32, u8 *, u32 *);
using PollFn = u32 (*)(u8 *, u32 *);
using ProfileFn = void (*)(const char *, const char *, const char *, int);
static ChatFn chatFn;
static ProfileFn profile;
static InitFn start;
static InvokeFn invoke;
static PollFn poll;
static bool active, retired, spawned;
static void (*resetSession)();
static std::deque<std::vector<HLEFunction>> tables;
static std::map<const HLEFunction *, HLEFunc> originals;

static bool Load() {
	if (!getenv("MONTICK_INFRA") || strcmp(getenv("MONTICK_INFRA"), "1") != 0 || !getenv("PSPRECOMP_INFRA_SERVER"))
		return false;
#ifdef MONTICK_ANDROID
	chatFn = MontickChat;
	profile = MontickProfile;
	start = MontickStart;
	resetSession = MontickReset;
	invoke = MontickInvoke;
	poll = MontickPoll;
#else
	HMODULE lib = LoadLibraryExW(L"MontickInfra.dll", nullptr,
								 LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!lib)
		return false;
	chatFn = (ChatFn)GetProcAddress(lib, "MontickChat");
	profile = (ProfileFn)GetProcAddress(lib, "MontickProfile");
	resetSession = (void (*)())GetProcAddress(lib, "MontickReset");
	start = (InitFn)GetProcAddress(lib, "Start");
	invoke = (InvokeFn)GetProcAddress(lib, "Invoke");
	poll = (PollFn)GetProcAddress(lib, "Poll");
#endif
	return profile && start && invoke && poll;
}

static void CallbackLoop(MIPSState *mips) {
	u32 args[8]{};
	u32 fn = poll(Memory::GetPointerWriteUnchecked(0x08000000), args);
	if (fn && Memory::IsValidAddress(fn)) {
		hleEnqueueCall(fn, 8, args, nullptr);
		hleNoLogVoid();
	} else {
		RETURN(sceKernelDelayThread(2000));
	}
}
// Appended after the normal module list to keep all stock syscall indices stable.
static void RegisterCallbacks() {
	static const HLEFunction functions[] = {{0x4D4F4E54, CallbackLoop, "MontickPoll", 'v', ""}};
	RegisterHLEModule("MontickNP", 1, functions);
}
// In DxD 1.1.5b the three newlib FILE objects overlap executable code.
// The first printf in the infrastructure callbacks initializes all three.
// Give newlib a private _reent with room for its stream objects before then.
static void SeparateStreams(u32 base) {
	constexpr u32 reent = 0x08a6c888;
	constexpr u32 files = 0x268, stride = 0x5c;
	auto read = [](u32 a) { return Memory::Read_Instruction(a).encoding; };
	if (read(reent - 4) != reent || read(reent + 4) != reent + files || read(reent + 8) != reent + files + stride ||
		read(reent + 12) != reent + files + 2 * stride || read(0x08a6cb4c) != 0x382100f0 ||
		read(0x08a6cbbc) != 0xaea2004c)
		return;
	Memory::Memset(base, 0, 0x400);
	Memory::Memcpy(base, Memory::GetPointerUnchecked(reent), files);
	for (u32 i = 0; i < 3; i++) {
		u32 ptr = base + files + i * stride;
		Memory::Memcpy(base + 4 + 4 * i, &ptr, 4);
	}
	Memory::Memcpy(reent - 4, &base, 4);
}
static void Dispatch(MIPSState *mips) {
	auto f = g_stack[0];
	if (!active) {
		const auto discID = g_paramSFO.GetValueString("DISC_ID");
		if (discID != "INFN00001" && discID != "UCES01422") {
			auto original = originals.at(f);
			if (original)
				original(mips);
			else
				RETURN(hleNoLog(-1));
			return;
		}
		u8 mac[6]{};
		auto str = getenv("MONTICK_MAC");
		if (!str ||
			sscanf(str, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", mac, mac + 1, mac + 2, mac + 3, mac + 4, mac + 5) != 6) {
			RETURN(hleNoLog(-1));
			return;
		}
		u32 size = 0x40400;
		u32 base = kernelMemory.Alloc(size, true, "MontickNP");
		if (!Memory::IsValidRange(base, size)) {
			RETURN(hleNoLog(-1));
			return;
		}
		SeparateStreams(base + 0x40000);
		// Read the per-game network profile after PPSSPP has loaded the game's settings.
		std::string name = g_Config.sInfrastructureUsername;
		if (name.empty())
			name = g_Config.sNickName;
		if (name.empty() || (name == "PPSSPP" && g_Config.sInfrastructureUsername.empty())) {
			char fallback[16];
			snprintf(fallback, sizeof(fallback), "Pata%02X%02X%02X", mac[3], mac[4], mac[5]);
			name = fallback;
		}
		profile(name.c_str(), getenv("PSPRECOMP_ONLINE_IDENT_FILE"), getenv("PSPRECOMP_INFRA_SERVER"), g_Config.bMontickIncognito);
		start(Memory::g_MemorySize, base, mac);

		active = true;
		chatAPI = chatFn;
	}
	// Start once the game has created the request. Running it synchronously
	// races the request ID that DxD stores after returning from this syscall.
	if (!spawned && f->ID == 0xCD86A656) {
		u32_le code[3]{};
		u32 entry = __CreateHLELoop(code, "MontickNP", "MontickPoll", "MontickCallbacks");
		// The allocator can reuse an address previously compiled as another thread's stub.
		mips->InvalidateICacheRangeDeferred(entry, sizeof(code));
		int thread = __KernelCreateThread("MontickNP", __KernelGetCurThreadModuleId(), entry, 0x26, 0x8000,
										  PSP_THREAD_ATTR_KERNEL, 0, true);
		if (thread <= 0) {

			RETURN(hleNoLog(-1));
			return;
		}
		spawned = __KernelStartThread(thread, 0, 0) == 0;
		if (!spawned) {
			RETURN(hleNoLog(-1));
			return;
		}
	}
	auto ram = Memory::GetPointerWriteUnchecked(0x08000000);
	if (!invoke(f->name, f->ID, ram, mips->r))
		mips->r[2] = (u32)-1;
	hleNoLogVoid();
}
static bool Enabled() {
	static const bool enabled = Load();
	return enabled;
}
static void Install(HLEModule &m) {
	if (!Enabled() || retired || !m.funcTable || m.numFunctions <= 0)
		return;
#include "targets.inl"
	auto orig = m.funcTable;
	for (int i = 0; i < m.numFunctions; i++) {
		auto &f = orig[i];
		if (!f.name)
			continue;
		bool match = false;
		for (auto id : ids)
			if (id == f.ID)
				match = true;
		for (auto name : names)
			if (!strcmp(name, f.name))
				match = true;
		if (!match)
			continue;
		if (m.funcTable == orig) {
			tables.emplace_back(orig, orig + m.numFunctions);
			m.funcTable = tables.back().data();
		}
		auto &copy = tables.back()[i];
		originals[&copy] = copy.func;
		copy.func = Dispatch;
	}
}
static void Shutdown() {
	chatAPI = nullptr;
	// Older client DLLs cannot drain their workers safely across boots.
	if (active) {
		if (resetSession)
			resetSession();
		else
			retired = true;
	}
	spawned = false;
	active = false;
	originals.clear();
	tables.clear();
}
} // namespace Montick
