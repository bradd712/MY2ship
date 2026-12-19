#pragma once
// Hooks called from upstream files. Everything else stays inside 2s2h/Roguelite.
#ifdef __cplusplus
extern "C" {
#endif
struct PlayState;
struct CollisionHeader;

struct CollisionHeader* Roguelite_OverrideCollision(struct PlayState* play, struct CollisionHeader* original);
void Roguelite_OverrideSceneSetup(struct PlayState* play);
int Roguelite_IsRunActive(void);
// Index of the worn mask in the chest mask list (see core/MaskPerks.h), or -1
int Roguelite_WornMask(void);
#ifdef __cplusplus
}
#endif
