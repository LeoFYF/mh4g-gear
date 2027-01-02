#pragma once
// Single app-owned exchange. Only the game thread accesses work[].
// The Android UI owns enabled, ready, held, pending, request and heartbeat.
// The renderer owns active and input timers. Neither side blocks the game.
typedef struct {
 int enabled,ready,active,scene;
 int held,pending,serial,request,seq,shown[50];
 int work[114],ack,selected,drawn;
 unsigned long long heartbeat,fireEnd,secondUntil,secondAt;
 int consumed,pulse;
 unsigned long long pulseEnd;
 int action,awayAction;
 // Normalized top-screen rect and native pouch HUD bounds in millionths.
 int top[4],bar[4];
 unsigned long long inputFrame,neutralUntil,useAt;
 // Coalesce simultaneous UI edges within one host frame.
 int tickPending;
 int sprint; // owned by the touch frame only
} Dial92;
#define READ92(x) __atomic_load_n(&(x),__ATOMIC_ACQUIRE)
#define SET92(x,v) __atomic_store_n(&(x),(v),__ATOMIC_RELEASE)
#ifndef __cplusplus
extern Dial92 *gear_dial92;
static inline Dial92 *dial92(void){return READ92(gear_dial92);}
#endif
