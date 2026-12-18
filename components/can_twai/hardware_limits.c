#include "can_core/limits.h"
#include "hal/twai_ll.h"

_Static_assert(kObd2C6BrpMin == TWAI_LL_BRP_MIN, "C6 BRP minimum changed");
_Static_assert(kObd2C6BrpMax == TWAI_LL_BRP_MAX, "C6 BRP maximum changed");
_Static_assert(kObd2C6Tseg1Max == TWAI_LL_TSEG1_MAX, "C6 TSEG1 limit changed");
_Static_assert(kObd2C6Tseg2Max == TWAI_LL_TSEG2_MAX, "C6 TSEG2 limit changed");
_Static_assert(kObd2C6SjwMax == TWAI_LL_SJW_MAX, "C6 SJW limit changed");
_Static_assert(TWAI_LL_PROP_MAX == 0, "Solver requires C6 propagation segment zero");
