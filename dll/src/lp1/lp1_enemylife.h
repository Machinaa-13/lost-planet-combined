#pragma once
// EnemyLife 2026-12-23: LP1 enemy life per level on LP1 stages (lp1_enemylife.cpp)
int Lp1EnemyLifeOn();
void Lp1EnemyLifeSetOn(int v);
long Lp1EnemyLifeUnits();   // units scaled since the start (setup + lives set later)
float Lp1EnemyLifeLast(int i);   // last unit: 0 life in, 1 LP2's answer, 2 ours
float Lp1EnemyLifeTake(void* unit, float lifeMax);   // lp1_tough: factor for this life max (1 = already scaled)
void Lp1EnemyLifeInstall();
