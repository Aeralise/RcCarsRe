/* Modern: the living things' blob shadow (src\modern\npcshadow.c). */
#ifndef NPCSHADOW_H
#define NPCSHADOW_H

struct R3DINST;

/* the shadow source of a shown creature for this frame (call in the class's timer step, after its move) */
void npcShadowAdd(struct R3DINST *inst);
/* the same spot with a radius and a grey of the caller's (modeitem.c); whatever CreatureShadows says */
void npcShadowSpot(struct R3DINST *inst, float radius, unsigned color);

#endif
