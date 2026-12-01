#pragma once
// Jogador com a física do Minecraft 1.7.10.
//  - A simulação roda em ticks fixos de 20 por segundo (0,05 s); a câmara interpola entre ticks.
//  - Unidades: blocos e blocos/tick, como no jogo.
//  - Caixa de colisão 0,6 x 1,8; olhos a 1,62 (1,54 agachado); degrau de 0,5 bloco.
//  - Ordem de colisão como no jogo: Y primeiro, depois X, depois Z.
// Inclui: água (nadar, afogar), vida em meios-corações, dano de queda e regeneração.
// Ainda sem: lava, escadas, gelo, teia, voo.
#include "World.hpp"
#include <algorithm>
#include <cmath>

namespace game {

struct Player {
    // posição atual / do tick anterior / de desenho (interpolada)
    double x = 8, y = 60, z = 8;
    double px = 8, py = 60, pz = 8;
    double rx = 8, ry = 60, rz = 8;
    // velocidade em blocos por tick
    double vx = 0, vy = 0, vz = 0;
    float yaw = 0, pitch = 0;
    bool onGround = false, collidedH = false, sneaking = false, sprinting = false;

    // O 1.7.10 original dá +0,2 blocos/tick para a frente ao pular correndo (sprint jump).
    // false = sem esse impulso extra (pular correndo não acelera mais que correr no chão).
    bool sprintJumpBoost = false;

    // --- Vida, ar e água ---------------------------------------------------------
    int health = 20;            // meios-corações: 20 = 10 corações
    int air = 300;              // ticks de ar (15 s debaixo de água)
    int hurtTime = 0;           // ticks do flash vermelho (10 ao levar dano)
    bool dead = false;
    bool inWater = false;       // corpo na água (nada)
    bool headInWater = false;   // olhos debaixo de água (afoga)
    double fallDistance = 0;

    static constexpr double HW = 0.3, H = 1.8, EYE = 1.62, EYE_SNEAK = 1.54;
    static constexpr double STEP = 0.5;
    static constexpr double TICK = 0.05;

    double eye() const { return sneaking ? EYE_SNEAK : EYE; }

    // Coloca o jogador num ponto sem interpolação (spawn, carregar mundo).
    void snap() { px = rx = x; py = ry = y; pz = rz = z; fallDistance = 0; }

    struct Box { double x0, y0, z0, x1, y1, z1; };

    Box box(double cx, double cy, double cz) const {
        return {cx - HW, cy, cz - HW, cx + HW, cy + H, cz + HW};
    }

    // Há bloco sólido sobrepondo a caixa? (usado no spawn e na borda ao agachar)
    bool hits(World& w, const Box& b) const {
        for (int by = int(std::floor(b.y0)); by <= int(std::floor(b.y1)); ++by)
            for (int bz = int(std::floor(b.z0)); bz <= int(std::floor(b.z1)); ++bz)
                for (int bx = int(std::floor(b.x0)); bx <= int(std::floor(b.x1)); ++bx)
                    if (w.solidPhys(bx, by, bz) &&
                        b.x1 > bx && b.x0 < bx + 1 && b.y1 > by && b.y0 < by + 1 &&
                        b.z1 > bz && b.z0 < bz + 1)
                        return true;
        return false;
    }

    bool collides(World& w, double cx, double cy, double cz) const {
        return hits(w, box(cx, cy, cz));
    }

    // Quanto a caixa pode andar em cada eixo antes de bater num bloco (blocos são cubos 1x1x1).
    double clipY(World& w, const Box& b, double d) const {
        if (d == 0) return d;
        int x0 = int(std::floor(b.x0)), x1 = int(std::floor(b.x1));
        int z0 = int(std::floor(b.z0)), z1 = int(std::floor(b.z1));
        int y0 = int(std::floor(std::min(b.y0, b.y0 + d))), y1 = int(std::floor(std::max(b.y1, b.y1 + d)));
        for (int by = y0; by <= y1; ++by)
            for (int bz = z0; bz <= z1; ++bz)
                for (int bx = x0; bx <= x1; ++bx) {
                    if (!w.solidPhys(bx, by, bz)) continue;
                    if (!(b.x1 > bx && b.x0 < bx + 1 && b.z1 > bz && b.z0 < bz + 1)) continue;
                    if (d > 0 && b.y1 <= by) d = std::min(d, by - b.y1);
                    else if (d < 0 && b.y0 >= by + 1) d = std::max(d, by + 1 - b.y0);
                }
        return d;
    }
    double clipX(World& w, const Box& b, double d) const {
        if (d == 0) return d;
        int y0 = int(std::floor(b.y0)), y1 = int(std::floor(b.y1));
        int z0 = int(std::floor(b.z0)), z1 = int(std::floor(b.z1));
        int x0 = int(std::floor(std::min(b.x0, b.x0 + d))), x1 = int(std::floor(std::max(b.x1, b.x1 + d)));
        for (int by = y0; by <= y1; ++by)
            for (int bz = z0; bz <= z1; ++bz)
                for (int bx = x0; bx <= x1; ++bx) {
                    if (!w.solidPhys(bx, by, bz)) continue;
                    if (!(b.y1 > by && b.y0 < by + 1 && b.z1 > bz && b.z0 < bz + 1)) continue;
                    if (d > 0 && b.x1 <= bx) d = std::min(d, bx - b.x1);
                    else if (d < 0 && b.x0 >= bx + 1) d = std::max(d, bx + 1 - b.x0);
                }
        return d;
    }
    double clipZ(World& w, const Box& b, double d) const {
        if (d == 0) return d;
        int y0 = int(std::floor(b.y0)), y1 = int(std::floor(b.y1));
        int x0 = int(std::floor(b.x0)), x1 = int(std::floor(b.x1));
        int z0 = int(std::floor(std::min(b.z0, b.z0 + d))), z1 = int(std::floor(std::max(b.z1, b.z1 + d)));
        for (int by = y0; by <= y1; ++by)
            for (int bz = z0; bz <= z1; ++bz)
                for (int bx = x0; bx <= x1; ++bx) {
                    if (!w.solidPhys(bx, by, bz)) continue;
                    if (!(b.y1 > by && b.y0 < by + 1 && b.x1 > bx && b.x0 < bx + 1)) continue;
                    if (d > 0 && b.z1 <= bz) d = std::min(d, bz - b.z1);
                    else if (d < 0 && b.z0 >= bz + 1) d = std::max(d, bz + 1 - b.z0);
                }
        return d;
    }

    static Box shifted(const Box& b, double dx, double dy, double dz) {
        return {b.x0 + dx, b.y0 + dy, b.z0 + dz, b.x1 + dx, b.y1 + dy, b.z1 + dz};
    }

    // Entity.moveEntity do jogo: Y, X, Z; degrau; borda ao agachar.
    void move(World& w, double dx, double dy, double dz) {
        double ox = dx, oy = dy, oz = dz;
        Box b = box(x, y, z);

        // Agachado no chão não cai da borda: encurta o passo em 0,05 até haver chão por baixo
        if (onGround && sneaking) {
            const double s = 0.05;
            while (dx != 0 && !hits(w, shifted(b, dx, -1.0, 0))) {
                if (dx < s && dx >= -s) dx = 0; else if (dx > 0) dx -= s; else dx += s;
                ox = dx;
            }
            while (dz != 0 && !hits(w, shifted(b, 0, -1.0, dz))) {
                if (dz < s && dz >= -s) dz = 0; else if (dz > 0) dz -= s; else dz += s;
                oz = dz;
            }
            while (dx != 0 && dz != 0 && !hits(w, shifted(b, dx, -1.0, dz))) {
                if (dx < s && dx >= -s) dx = 0; else if (dx > 0) dx -= s; else dx += s;
                if (dz < s && dz >= -s) dz = 0; else if (dz > 0) dz -= s; else dz += s;
                ox = dx; oz = dz;
            }
        }

        // Movimento normal
        double cdy = clipY(w, b, dy); b = shifted(b, 0, cdy, 0);
        double cdx = clipX(w, b, dx); b = shifted(b, cdx, 0, 0);
        double cdz = clipZ(w, b, dz); b = shifted(b, 0, 0, cdz);

        // Degrau: tenta subir até 0,5, andar, e descer; fica com o caminho que andou mais
        bool groundish = onGround || (oy != cdy && oy < 0);
        if (groundish && (ox != cdx || oz != cdz)) {
            Box s = box(x, y, z);
            double sy = clipY(w, s, STEP); s = shifted(s, 0, sy, 0);
            double sx = clipX(w, s, ox);   s = shifted(s, sx, 0, 0);
            double sz = clipZ(w, s, oz);   s = shifted(s, 0, 0, sz);
            double down = clipY(w, s, -sy); s = shifted(s, 0, down, 0);
            if (sx * sx + sz * sz > cdx * cdx + cdz * cdz) {
                b = s; cdx = sx; cdz = sz; cdy = sy + down;
            }
        }

        x = (b.x0 + b.x1) / 2; y = b.y0; z = (b.z0 + b.z1) / 2;
        onGround = oy != cdy && oy < 0;
        collidedH = ox != cdx || oz != cdz;
        if (ox != cdx) vx = 0;
        if (oz != cdz) vz = 0;
        if (oy != cdy) vy = 0;
    }

    // ---- Vida --------------------------------------------------------------
    void hurt(int amount) {
        if (dead || amount <= 0) return;
        health -= amount;
        hurtTime = 10;
        if (health <= 0) { health = 0; dead = true; }
    }

    void revive() {
        health = 20; air = 300; hurtTime = 0; dead = false;
        inWater = headInWater = false;
        fallDistance = 0; regenTimer = 0;
        vx = vy = vz = 0;
    }

    // ---- Água --------------------------------------------------------------
    // Há água a tocar a caixa? (para nadar, a caixa é encolhida 0,4 em cima e em baixo, como no jogo)
    bool waterIn(World& w, const Box& b) const {
        for (int by = int(std::floor(b.y0)); by <= int(std::floor(b.y1)); ++by)
            for (int bz = int(std::floor(b.z0)); bz <= int(std::floor(b.z1)); ++bz)
                for (int bx = int(std::floor(b.x0)); bx <= int(std::floor(b.x1)); ++bx)
                    if (w.get(bx, by, bz) == WATER) return true;
        return false;
    }
    bool touchingWater(World& w) const {
        Box b = {x - HW + 0.001, y + 0.4 + 0.001, z - HW + 0.001,
                 x + HW - 0.001, y + H - 0.4 - 0.001, z + HW - 0.001};
        return waterIn(w, b);
    }
    bool eyeInWater(World& w) const {
        return w.get(int(std::floor(x)), int(std::floor(y + eye())), int(std::floor(z))) == WATER;
    }

    // Um tick do jogo. strafe: direita(+); fwd: frente(+); ambos em [-1,1].
    void tick(World& w, double strafe, double fwd, bool jump, bool sneak, bool sprintAllowed) {
        px = x; py = y; pz = z;
        const double startY = y;

        // Morto: sem controlo (o corpo só cai e para)
        if (dead) { strafe = fwd = 0; jump = false; sneak = false; sprintAllowed = false; }
        sneaking = sneak;

        if (hurtTime > 0) --hurtTime;
        inWater = touchingWater(w);
        headInWater = eyeInWater(w);

        // Afogamento: 15 s de ar; depois 1 coração por segundo
        if (!dead) {
            if (headInWater) {
                if (--air <= -20) { air = 0; hurt(2); }
            } else {
                air = 300;
            }
        }

        if (std::fabs(vx) < 0.005) vx = 0;
        if (std::fabs(vy) < 0.005) vy = 0;
        if (std::fabs(vz) < 0.005) vz = 0;

        // Correr: só andando para a frente, sem agachar, sem bater numa parede e fora de água
        sprinting = sprintAllowed && fwd >= 0.8 && !sneak && !collidedH && !inWater;
        if (sneak) { strafe *= 0.3; fwd *= 0.3; }

        const double yr = double(yaw);
        const double fxv = -std::sin(yr), fzv = -std::cos(yr);   // frente
        const double rxv = std::cos(yr),  rzv = -std::sin(yr);   // direita

        if (jumpTicks > 0) --jumpTicks;
        if (!jump) jumpTicks = 0;

        // O jogo multiplica a entrada de movimento por 0,98 (EntityLivingBase.onLivingUpdate)
        strafe *= 0.98; fwd *= 0.98;

        // Aceleração horizontal (moveFlying do jogo)
        auto accelerate = [&](double friction) {
            double len = strafe * strafe + fwd * fwd;
            if (len >= 1.0e-4) {
                len = std::sqrt(len);
                if (len < 1.0) len = 1.0;
                len = friction / len;
                double sx = strafe * len, sf = fwd * len;
                vx += sx * rxv + sf * fxv;
                vz += sx * rzv + sf * fzv;
            }
        };

        if (inWater) {
            // Nadar: aceleração fraca, muito atrito, quase sem gravidade; saltar sobe
            accelerate(0.02);
            if (jump) vy += 0.04;
            move(w, vx, vy, vz);
            vx *= 0.8; vy *= 0.8; vz *= 0.8;
            vy -= 0.02;
            // Encostado a uma margem com espaço 0,6 acima: impulso para sair da água
            if (collidedH) {
                Box t = box(x + vx, startY + 0.6 + vy, z + vz);
                if (!hits(w, t) && !waterIn(w, t)) vy = 0.3;
            }
        } else {
            // Pulo (repete a cada 10 ticks se segurar)
            if (jump && onGround && jumpTicks == 0) {
                vy = 0.42;
                if (sprinting && sprintJumpBoost) { vx += fxv * 0.2; vz += fzv * 0.2; }
                jumpTicks = 10;
            }

            // Aceleração: no chão depende do atrito do bloco (0,6); no ar é fixa
            double slip = onGround ? 0.6 * 0.91 : 0.91;
            double f3 = 0.16277136 / (slip * slip * slip);
            double speed = 0.1 * (sprinting ? 1.3 : 1.0);
            accelerate(onGround ? speed * f3 : (sprinting ? 0.026 : 0.02));

            move(w, vx, vy, vz);

            // Gravidade e atrito
            slip = onGround ? 0.6 * 0.91 : 0.91;
            vy -= 0.08;
            vy *= 0.98;
            vx *= slip;
            vz *= slip;
        }

        // Dano de queda: cada bloco acima de 3 tira meio coração; água amortece tudo
        if (touchingWater(w)) {
            fallDistance = 0;
        } else if (onGround) {
            if (fallDistance > 3.0) hurt(int(std::ceil(fallDistance - 3.0)));
            fallDistance = 0;
        } else if (y < startY) {
            fallDistance += startY - y;
        }

        // Regeneração natural: meio coração a cada 4 s (como com a barra de fome cheia)
        if (!dead && health < 20) {
            if (++regenTimer >= 80) { ++health; regenTimer = 0; }
        } else {
            regenTimer = 0;
        }
    }

    // Avança dt segundos: roda os ticks inteiros e interpola o resto para a câmara.
    void update(World& w, float dt, float moveX, float moveFwd, bool jump,
                bool sneak = false, bool sprint = false) {
        acc += double(dt);
        if (acc > 0.25) acc = 0.25;
        while (acc >= TICK) {
            tick(w, moveX, moveFwd, jump, sneak, sprint);
            acc -= TICK;
        }
        double a = acc / TICK;
        rx = px + (x - px) * a;
        ry = py + (y - py) * a;
        rz = pz + (z - pz) * a;
    }

    void dir(float& fx, float& fy, float& fz) const {
        fx = -std::sin(yaw) * std::cos(pitch);
        fy = std::sin(pitch);
        fz = -std::cos(yaw) * std::cos(pitch);
    }

private:
    double acc = 0;
    int jumpTicks = 0;
    int regenTimer = 0;
};

} // namespace game
