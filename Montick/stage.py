import pathlib as p

def stage(rt):
    src=rt/'src'
    out=p.Path(__file__).resolve().parents[1]/'Lab/obj'
    out.mkdir(exist_ok=True, parents=True)
    np=(src/'hle/psp_hle_np_matching2.cpp').read_text(encoding='utf8')
    # Network workers only write host staging memory. Copy into the PSP on its CPU thread.
    assert np.count('g_rdram + (a & kAddrMask)')==1
    np=np.replace('g_rdram + (a & kAddrMask)','stage_slot(a)').replace('g_rdram = rdram;', '').replace('uint8_t* g_rdram = nullptr;', 'constexpr auto g_rdram = nullptr;')
    # Each PPSSPP boot allocates its own kernel arena.
    assert np.count('if (base == 0) base = psp_alloc_kernel_memory') == 1
    np=np.replace('if (base == 0) base = psp_alloc_kernel_memory', 'base = psp_alloc_kernel_memory')
    np += r"""
#include <future>
void montick_drain_matching() {
    // Disconnect joins the network threads. A second fence drains events
    // those threads posted behind the disconnect while it was pending.
    std::promise<void> done;
    auto finished = done.get_future();
    worker().post([&done] {
        infra::client().disconnect();
        worker().post([&done] { done.set_value(); });
    });
    finished.wait();
    std::lock_guard<std::mutex> lock(st().mu);
    st().started = false;
    st().next_req = st().sig_cb = st().sig_arg = 0;
    st().rooms.clear();
    st().search_capacity.clear();
}
"""
    (out/'np2.cpp').write_text(np,encoding='utf8')
    return out
