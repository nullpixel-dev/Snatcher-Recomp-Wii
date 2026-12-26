The few standard headers that the translated code sees when the builder compiles it, so that no C++ library has to come with it.
Only the layouts matter: they are the ones devkitPPC's have (checked when the game is built: `kSlotAbi` in runtime/gen_slot.h).
