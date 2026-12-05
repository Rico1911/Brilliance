/* Brilliance (0.4.0, GitHub #5): the startup link probe's engine side (diag/linkprobe.h).
 *
 * Every serving card is timed, one card at a time: copies to and from several cards at once share
 * the host's memory and would understate the fast links. A threaded engine walks its ranks on the
 * calling thread; a process-per-card job takes turns, rank by rank, each turn closed by an
 * agreement (Ctl::agree_*, numbered by call order and the same in every process), and the figures
 * then meet in one agree_all so rank 0's log carries the comparison. Each process prints its own
 * card's line. Off (link-probe: off) or on the host backend, nothing is measured, printed or
 * agreed, the same in every process of a job. */
#include "engine_priv.h"
#include "diag/linkprobe.h"
#include "ppc/ctl.h"

namespace rad {

int Engine::link_probe_run() {
    if (!cfg_.link_probe || device_is_host() || ranks_.empty()) return RAD_OK;
    const int prev = dev_current();
    std::vector<diag::LinkFigure> figs;
    auto probe = [&](Rank& r) {
        diag::LinkFigure f{};
        f.rank = r.index;
        if (diag::link_probe_card(r.device, diag::kLinkProbeBytes, &f) != RAD_OK)
            RAD_INFO("link: rank %d: the probe could not make its 32 MiB buffers; not measured",
                     r.index);
        else
            RAD_INFO("%s", diag::link_line(f).c_str());
        figs.push_back(f);
    };
    if (ppc_) {
        if (ranks_.size() != 1) return RAD_E_STATE;
        Rank& mine = *ranks_[0];
        for (int turn = 0; turn < cfg_.tp; ++turn) {
            if (turn == mine.index) probe(mine);
            int64_t done = 0;
            RAD_TRY(ppc_agree_max("link.turn", &done));
        }
        if (figs.size() != 1) return RAD_E_STATE;
        std::vector<diag::LinkFigure> all((size_t)cfg_.tp);
        RAD_TRY(ppc_->agree_all("link.probe", &figs[0], (int64_t)sizeof(diag::LinkFigure),
                                all.data()));
        figs = std::move(all);
    } else {
        for (auto& r : ranks_) probe(*r);
    }
    if (prev >= 0) (void)rad_dev_set(prev);
    if (ppc_ && !ppc_leader()) return RAD_OK;
    const std::string w = diag::link_slow_warning(figs);
    if (!w.empty()) RAD_WARN("%s", w.c_str());
    return RAD_OK;
}

}  /* namespace rad */
