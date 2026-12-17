// Routing: the run order of the mono blocks and where the profile sits.
#include "audio/effects.h"
#include <cassert>
#include <cmath>
#include <vector>
#include "reverb_storage.hpp"

namespace {
uint32_t route_of(const coyopedal_fx_block_t (&order)[5], unsigned split) {
    uint32_t word = 0;
    for (unsigned i = 0; i < 5; ++i)
        word |= static_cast<uint32_t>(order[i]) << (3 * i);
    return word | (split << 15);
}
} // namespace

int main() {
    attach_reverb_storage();
    coyopedal_fx_init();

    // Zero and garbage read as the default chain.
    assert(!coyopedal_fx_route_valid(0));
    assert(coyopedal_fx_route_valid(COYOPEDAL_FX_ROUTE_DEFAULT));
    assert(coyopedal_fx_route_normalize(0) == COYOPEDAL_FX_ROUTE_DEFAULT);
    assert(coyopedal_fx_route_split(COYOPEDAL_FX_ROUTE_DEFAULT) == 4);
    assert(coyopedal_fx_route_block(COYOPEDAL_FX_ROUTE_DEFAULT, 2) == COYOPEDAL_FX_MODULATION);
    assert(coyopedal_fx_route_block(COYOPEDAL_FX_ROUTE_DEFAULT, 4) == COYOPEDAL_FX_DELAY);
    // The reverb cannot be routed, and no block may appear twice.
    const coyopedal_fx_block_t with_reverb[5] = {COYOPEDAL_FX_GATE, COYOPEDAL_FX_COMPRESSOR,
                                                 COYOPEDAL_FX_REVERB, COYOPEDAL_FX_OVERDRIVE,
                                                 COYOPEDAL_FX_DELAY};
    assert(!coyopedal_fx_route_valid(route_of(with_reverb, 2)));
    const coyopedal_fx_block_t twice[5] = {COYOPEDAL_FX_GATE, COYOPEDAL_FX_GATE,
                                           COYOPEDAL_FX_MODULATION, COYOPEDAL_FX_OVERDRIVE,
                                           COYOPEDAL_FX_DELAY};
    assert(!coyopedal_fx_route_valid(route_of(twice, 2)));

    // Drive after the amp, delay before it.
    const coyopedal_fx_block_t moved[5] = {COYOPEDAL_FX_GATE, COYOPEDAL_FX_DELAY,
                                           COYOPEDAL_FX_COMPRESSOR, COYOPEDAL_FX_MODULATION,
                                           COYOPEDAL_FX_OVERDRIVE};
    const uint32_t route = route_of(moved, 2);
    assert(coyopedal_fx_route_valid(route));
    coyopedal_fx_set_route(route);
    assert(coyopedal_fx_route() == route);
    coyopedal_fx_set_enabled(COYOPEDAL_FX_OVERDRIVE, true);
    coyopedal_fx_set_enabled(COYOPEDAL_FX_DELAY, true);
    const unsigned snapshot = coyopedal_fx_chain_snapshot();
    assert(coyopedal_fx_pre_mask(snapshot) ==
           ((1U << COYOPEDAL_FX_GATE) | (1U << COYOPEDAL_FX_DELAY)));
    assert(coyopedal_fx_post_mask(snapshot) == (1U << COYOPEDAL_FX_OVERDRIVE));

    // A plain mask (no route bits) still runs the default chain.
    const unsigned plain = coyopedal_fx_enabled_mask();
    assert(coyopedal_fx_post_mask(plain) == (1U << COYOPEDAL_FX_DELAY));

    // The drive now runs in the post stage: the pre stage leaves a quiet sine
    // well below the drive's clipping alone, the post stage changes it.
    std::vector<float> pre(256), post(256);
    for (unsigned i = 0; i < pre.size(); ++i)
        pre[i] = post[i] = 0.25F * std::sin(0.05F * static_cast<float>(i));
    const unsigned only_drive = (snapshot & ~0xFFU) | (1U << COYOPEDAL_FX_OVERDRIVE);
    std::vector<float> original = pre;
    coyopedal_fx_process_pre_masked(pre.data(), pre.size(), only_drive);
    assert(pre == original);
    coyopedal_fx_process_delay_masked(post.data(), post.size(), only_drive);
    bool changed = false;
    for (unsigned i = 0; i < post.size(); ++i)
        changed |= post[i] != original[i];
    assert(changed);

    // Invalid words select the default.
    coyopedal_fx_set_route(0x3FFFF);
    assert(coyopedal_fx_route() == COYOPEDAL_FX_ROUTE_DEFAULT);
    return 0;
}
