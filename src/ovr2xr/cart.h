// cart.h - R5: a shopping cart that rolls (cart_logic.h; plan 2026-12-15-spiked-props-and-carts.md). Plugin side, game thread. Log: [CART].
// A cart is a static mesh in every level: it becomes a prop, and so rolls, only where the swap list (dlvr_clutter.scr, MAIN's) names it.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PropCart;   // prop_cart - R5. DEFAULT ON (off: it is dragged on its runners like any crate)

void CartTick(uintptr_t player);
// The hold asks: how much may this hand lift the cart now (N)? 0 = obj is no rolling cart: hold it as any prop. risenM = the palm above its place.
float CartLiftN(const void* obj, float risenM, float handN);
// Public test 2: the point of a cart's grab bar nearest the palm, if it is within maxM of it (any cart, rolling or not). The hand takes the bar there.
bool CartBarAt(void* obj, const float palm[3], float maxM, float out[3]);

}  // namespace dlvr
