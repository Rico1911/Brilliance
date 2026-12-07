/* rad_q4_switch.h -- Brilliance research switches for the Qwen4 optimisation set.
 *
 * One place for the opt-in, environment-only switches this checkout adds around upstream's
 * Qwen4/DFlash2 code, so that every candidate optimisation can be measured alone and in
 * combination without a second build. Each switch is off by default: the engine behaves exactly
 * as stock Brilliance 0.4.0 until it is set -- except the fused-op set on qwen4exp_fp8 (RF-02,
 * q4_fused_on below), which that plugin turns on by default. Every switch is documented in REFERENCE.md
 * ("Engine debugging") and in Projektmappe/Coder/FLAGS.csv.
 *
 * The switches are read in `declare` only: the resulting op handles (0 or not) carry the decision
 * into the step, so a step path reads no environment.
 */
#ifndef RAD_Q4_SWITCH_H
#define RAD_Q4_SWITCH_H

#include <cstdlib>

namespace rad {
namespace arch {

/* True when the variable is set to anything but `0` (an unset variable returns `def`). */
inline bool q4_opt_on(const char* name, bool def = false) {
    const char* e = std::getenv(name);
    if (!e) return def;
    return !(e[0] == '0' && !e[1]);
}

/* The fused-op switches (RADIANCE_Q4_ATTN_QKV_MULTI, _DF2_QKV, _DF2_NORMQ, _DF2_CONV_FUSED,
 * _QSA_FUSED): unset, they take this module's default. A model plugin whose qualification covered
 * them turns it on at the top of its declare (qwen4exp_fp8, RF-02: bit-identical outputs, C1
 * decode about +1 %); every other plugin keeps them off. Setting a switch to 0 still disables it. */
inline bool g_q4_fused_default = false;
inline bool q4_fused_on(const char* name) { return q4_opt_on(name, g_q4_fused_default); }

}  /* namespace arch */
}  /* namespace rad */

#endif  /* RAD_Q4_SWITCH_H */
