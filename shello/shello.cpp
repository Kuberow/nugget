/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

// NOVA is an automatic PlayStation boot animation. It runs the animated
// geometric logo sequence and tracker soundtrack, then plays its outro and
// fades completely to black before handing control to a bootable game disc.
// There is deliberately no dashboard, menu, or controller interaction.
//
// psyqo's Application::run() never returns (it is an infinite frame loop), so
// the "exit main when ready to boot" behaviour is implemented with the BIOS
// setjmp/longjmp syscalls: main() sets a jump buffer before run(), and the
// boot sequence longjmps back to it.

#include <stdint.h>

#include "common/hardware/dma.h"
#include "common/hardware/hwregs.h"
#include "common/hardware/pcsxhw.h"
#include "common/psxlibc/setjmp.h"
#include "common/syscalls/syscalls.h"
#include "psyqo/application.hh"
#include "psyqo/fragments.hh"
#include "psyqo/gpu.hh"
#include "psyqo/ordering-table.hh"
#include "psyqo/primitives/lines.hh"
#include "psyqo/primitives/misc.hh"
#include "psyqo/primitives/quads.hh"
#include "psyqo/scene.hh"
#include "shello/cdcheck.hh"
#include "shello/fixedmath.hh"
#include "shello/hull.hh"
#include "shello/sound.hh"

using namespace shello;

namespace {

constexpr int WIDTH = 640;
constexpr int HEIGHT = 480;

// Raw 8.24 unit (the original's ONE == 16777216) used for the lerp bookkeeping
// that the shell keeps in plain integers.
constexpr int32_t ONE_I = 1 << 24;
constexpr unsigned DC_2PI = 2048;
constexpr unsigned DC_PI2 = 512;
constexpr unsigned DC_PI4 = 256;

constexpr Fixed fixedRaw(int32_t raw) { return Fixed(raw, Fixed::RAW); }

class Shell final : public psyqo::Application {
    void prepare() override;
    void createScene() override;

  public:
    // Tear down the live subsystems and longjmp back to main(), which then
    // returns so the BIOS can continue booting. This is the psyqo equivalent
    // of the original shell breaking out of its main loop.
    [[noreturn]] void requestBoot();

    psyqo::Trig<24> m_trig;
    Sound m_sound;
    CDChecker m_checker;
    unsigned m_fps = 60;

    struct JmpBuf m_exitJmpBuf;
};

class MainScene final : public psyqo::Scene {
    void start(StartReason reason) override;
    void frame() override;

    // --- model -------------------------------------------------------------
    // clang-format off
    //           x
    //     *------>
    //    /|
    //  z/ |      6--------7
    //  L  |y    /|       /|
    //     V    2--------3 |
    //          | |      | |
    //          | 5------|-4
    //          |/       |/
    //          1--------0
    // clang-format on
    static constexpr Vec3 c_modelVertices[8] = {
        {.x = 1.0, .y = 1.0, .z = 1.0},    {.x = -1.0, .y = 1.0, .z = 1.0},  {.x = -1.0, .y = -1.0, .z = 1.0},
        {.x = 1.0, .y = -1.0, .z = 1.0},   {.x = 1.0, .y = 1.0, .z = -1.0},  {.x = -1.0, .y = 1.0, .z = -1.0},
        {.x = -1.0, .y = -1.0, .z = -1.0}, {.x = 1.0, .y = -1.0, .z = -1.0},
    };
    static constexpr unsigned c_modelQuads[6][4] = {
        {0, 1, 2, 3}, {0, 4, 5, 1}, {0, 3, 7, 4}, {4, 7, 6, 5}, {2, 6, 7, 3}, {1, 5, 6, 2},
    };
    static constexpr Vec3 c_modelNormals[6] = {
        {.x = 0.0, .y = 0.0, .z = 1.0},  {.x = 0.0, .y = 1.0, .z = 0.0},  {.x = 1.0, .y = 0.0, .z = 0.0},
        {.x = 0.0, .y = 0.0, .z = -1.0}, {.x = 0.0, .y = -1.0, .z = 0.0}, {.x = -1.0, .y = 0.0, .z = 0.0},
    };

    // --- colours -----------------------------------------------------------
    static constexpr psyqo::Color c_black = {{.r = 0, .g = 0, .b = 0}};
    static constexpr psyqo::Color c_white = {{.r = 255, .g = 255, .b = 255}};
    static constexpr psyqo::Color c_bgIdle = {{.r = 3, .g = 8, .b = 20}};
    static constexpr psyqo::Color c_fgIdle = {{.r = 70, .g = 205, .b = 255}};
    static constexpr psyqo::Color c_bgError = {{.r = 60, .g = 18, .b = 0}};
    static constexpr psyqo::Color c_fgError = {{.r = 220, .g = 156, .b = 156}};
    // NOVA's completed-logo palette stays in the midnight-blue / ice-cyan range.
    static constexpr psyqo::Color c_bgSuccess = {{.r = 3, .g = 8, .b = 20}};
    static constexpr psyqo::Color c_fgSuccess = {{.r = 190, .g = 238, .b = 255}};

    // --- rotation speeds ---------------------------------------------------
    static constexpr Fixed c_xRotSpeedIdle = fixedRaw(3 * ONE_I / (2 * DC_2PI));
    static constexpr Fixed c_yRotSpeedIdle = fixedRaw(4 * ONE_I / (3 * DC_2PI));
    static constexpr Fixed c_zRotSpeedIdle = fixedRaw(ONE_I / DC_2PI);
    static constexpr Fixed c_xRotSpeedError = fixedRaw(0);
    static constexpr Fixed c_yRotSpeedError = fixedRaw(ONE_I / (DC_2PI * 3));
    static constexpr Fixed c_zRotSpeedError = fixedRaw(0);

    // --- live state --------------------------------------------------------
    // v: first 8 entries are the projected cube vertices, last 8 the hull work
    // buffer (convexHull writes its result there).
    Vec2 m_v[16];
    Fixed m_n[6];

    int m_hull = 0;
    int m_hullFrame = 0;

    unsigned m_frameCounter = 0;
    int m_phase = 0;

    int32_t m_quarterSecLerpSpeed = 0;

    psyqo::Color m_bg;
    psyqo::Color m_fg;
    psyqo::Color m_blackCol;

    Fixed m_xRotSpeed = c_xRotSpeedIdle;
    Fixed m_yRotSpeed = c_yRotSpeedIdle;
    Fixed m_zRotSpeed = c_zRotSpeedIdle;
    Fixed m_xRotAccel = fixedRaw(0);
    Fixed m_yRotAccel = fixedRaw(0);
    Fixed m_zRotAccel = fixedRaw(0);
    Fixed m_xRot = fixedRaw(0);
    Fixed m_yRot = fixedRaw(0);
    Fixed m_zRot = fixedRaw(ONE_I / 8);
    Fixed m_scale = fixedRaw(ONE_I);

    int m_scheduleBoot = 0;
    int m_bootFrames = 0;
    bool m_wasError = false;
    bool m_wasSuccess = false;

    // --- lerp engine -------------------------------------------------------
    // The original keyframes colours and rotation speeds with a tiny lerp
    // engine. Two flavours are used: colour (C) and 8.24-domain scalar (D).
    enum LerpId {
        LERP_TO_IDLE,
        LERP_TO_SUCCESS,
        LERP_TO_ERROR,
        LERP_TO_OUTRO,
        LERP_TO_BLACK,
    };
    enum LerpType { LERPD, LERPC };
    struct Lerp {
        Fixed ds, dd;
        Fixed *dr;
        psyqo::Color cs, cd;
        psyqo::Color *cr;
        int32_t p;
        int32_t speed;
        LerpType type;
    };
    Lerp m_lerps[7];

    // --- render chain ------------------------------------------------------
    // Everything is drawn through a DMA chain (ordering table), never via
    // immediate sendPrimitive: mixing immediate polygons with the frame-flip
    // DMA chain desyncs the GPU FIFO. Double-buffered by parity because the
    // previous frame's chain may still be transferring.
    static constexpr unsigned OT_SIZE = 32;
    psyqo::OrderingTable<OT_SIZE> m_ots[2];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::FastFill> m_clear[2];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::Quad> m_faceFrags[2][6];
    psyqo::Fragments::SimpleFragment<psyqo::Prim::Line> m_lineFrags[2][8];
    // Twelve vector strokes form the custom NOVA wordmark. They are revealed
    // progressively over the spinning emblem during the boot animation.
    psyqo::Fragments::SimpleFragment<psyqo::Prim::Line> m_logoFrags[2][12];
    // NOVA's own procedural orbital/energy geometry: three independent rings,
    // 32 segments each. No stock cube or convex-hull renderer is used.
    psyqo::Fragments::SimpleFragment<psyqo::Prim::Line> m_novaFrags[2][108];

    void initLerps();
    void startLerp(LerpId id);
    void applyLerps();
    void calculateFrame();
    void facesSort(unsigned *faces, int count);
    void render();
};

Shell g_shell;
MainScene g_mainScene;

// Project an 8.24 screen-space point to integer GPU coordinates. The shell
// scales by 128 (>>17 of an 8.24 unit) and centres the 640x480 frame. The
// aspect correction below works out to identity at 640x480 but is kept to
// mirror the original arithmetic exactly.
psyqo::Vertex project(const Vec2 &v) {
    int32_t x = v.x.raw() >> 17;
    int32_t y = v.y.raw() >> 17;
    y = y * HEIGHT * 4 / (WIDTH * 3);
    psyqo::Vertex r;
    r.x = int16_t(x + WIDTH / 2);
    r.y = int16_t(y + HEIGHT / 2);
    return r;
}

}  // namespace

void Shell::prepare() {
    // Region detection mirrors the BIOS: 'E' in the kernel header marks PAL.
    bool isPAL = (*((char *)0xbfc7ff52) == 'E');
    m_fps = isPAL ? 50 : 60;

    psyqo::GPU::Configuration config;
    config.set(psyqo::GPU::Resolution::W640)
        .set(isPAL ? psyqo::GPU::VideoMode::PAL : psyqo::GPU::VideoMode::NTSC)
        .set(psyqo::GPU::ColorMode::C15BITS)
        .set(psyqo::GPU::Interlace::INTERLACED);
    gpu().initialize(config);

    m_checker.prepare(gpu());
    m_sound.init(gpu());
}

void Shell::createScene() {
    // Start the animation and disc detector together. NOVA is fully automatic:
    // a valid game disc is launched as soon as the animation has completed.
    pushScene(&g_mainScene);
    m_checker.start();
}

void Shell::requestBoot() {
    // The frame loop leaves the last chain in flight. Let it drain before
    // leaving, or the game starts with GPU DMA still running and resets it
    // mid-transfer.
    gpu().waitChainIdle();
    for (unsigned c = 0; c < 7; c++) {
        while (DMA_CTRL[c].CHCR & 0x01000000);
    }
    while (!(GPU_STATUS & 0x04000000));
    m_sound.uninit(gpu());
    // Hand the game what the retail shell leaves: no OTC DMA interrupt (psyqo
    // enables it, the retail shell does not) and GPU DMA direction off (psyqo
    // leaves it on FIFO).
    DICR = DICR & 0x00bf0000;
    GPU_STATUS = 0x04000000;
    // psyqo turns on the emulator's kernel checker; the game must not inherit it.
    pcsx_checkKernel(0);
    syscall_longjmp(&m_exitJmpBuf, 1);
}

void MainScene::start(StartReason reason) {
    (void)reason;
    m_quarterSecLerpSpeed = 4 * ONE_I / g_shell.m_fps;
    m_bg = m_fg = m_blackCol = c_black;
    initLerps();
    startLerp(LERP_TO_IDLE);
}

void MainScene::initLerps() {
    for (auto &l : m_lerps) {
        l = Lerp{};
        l.type = LERPC;
    }
    m_lerps[0].type = LERPC;
    m_lerps[0].cr = &m_bg;
    m_lerps[1].type = LERPC;
    m_lerps[1].cr = &m_fg;
    m_lerps[2].type = LERPC;
    m_lerps[2].cr = &m_blackCol;
    m_lerps[3].type = LERPD;
    m_lerps[3].dr = &m_xRotSpeed;
    m_lerps[4].type = LERPD;
    m_lerps[4].dr = &m_yRotSpeed;
    m_lerps[5].type = LERPD;
    m_lerps[5].dr = &m_zRotSpeed;
    m_lerps[6].type = LERPD;
    m_lerps[6].dr = &m_scale;
    m_lerps[6].ds = fixedRaw(ONE_I);
    m_lerps[6].dd = fixedRaw(ONE_I >> 3);
}

void MainScene::startLerp(LerpId lerpID) {
    m_lerps[0].p = m_lerps[1].p = m_lerps[2].p = m_lerps[3].p = m_lerps[4].p = m_lerps[5].p = 0;
    m_lerps[0].speed = m_lerps[1].speed = m_lerps[3].speed = m_lerps[4].speed = m_lerps[5].speed =
        m_quarterSecLerpSpeed;
    m_lerps[0].cs = *m_lerps[0].cr;
    m_lerps[1].cs = *m_lerps[1].cr;
    m_lerps[2].cs = *m_lerps[2].cr;
    m_lerps[3].ds = *m_lerps[3].dr;
    m_lerps[4].ds = *m_lerps[4].dr;
    m_lerps[5].ds = *m_lerps[5].dr;
    switch (lerpID) {
        case LERP_TO_IDLE:
            m_lerps[0].cd = c_bgIdle;
            m_lerps[1].cd = c_fgIdle;
            m_lerps[3].dd = c_xRotSpeedIdle;
            m_lerps[4].dd = c_yRotSpeedIdle;
            m_lerps[5].dd = c_zRotSpeedIdle;
            break;
        case LERP_TO_SUCCESS:
            m_lerps[0].cd = c_bgSuccess;
            m_lerps[1].cd = c_fgSuccess;
            m_lerps[3].dd = c_xRotSpeedIdle;
            m_lerps[4].dd = c_yRotSpeedIdle;
            m_lerps[5].dd = c_zRotSpeedIdle;
            break;
        case LERP_TO_ERROR:
            m_lerps[0].cd = c_bgError;
            m_lerps[1].cd = c_fgError;
            m_lerps[3].dd = c_xRotSpeedError;
            m_lerps[4].dd = c_yRotSpeedError;
            m_lerps[5].dd = c_zRotSpeedError;
            break;
        case LERP_TO_OUTRO:
            m_lerps[0].cd = c_white;
            m_lerps[1].cd = c_white;
            m_lerps[2].cd = c_white;
            m_lerps[0].speed = m_lerps[1].speed = m_lerps[2].speed = m_lerps[6].speed = m_quarterSecLerpSpeed >> 2;
            m_lerps[3].speed = m_lerps[4].speed = m_lerps[5].speed = 0;
            break;
        case LERP_TO_BLACK:
            m_lerps[0].cd = c_black;
            m_lerps[1].cd = c_black;
            m_lerps[2].cd = c_black;
            m_lerps[0].speed = m_lerps[1].speed = m_lerps[2].speed = m_quarterSecLerpSpeed >> 2;
            break;
    }
}

void MainScene::applyLerps() {
    for (auto &l : m_lerps) {
        if (l.speed == 0) continue;
        int32_t p = l.p;
        if (p >= ONE_I) l.speed = 0;
        switch (l.type) {
            case LERPD:
                *l.dr = lerp(l.ds, l.dd, fixedRaw(p));
                break;
            case LERPC:
                *l.cr = lerp(l.cs, l.cd, p >> 16);
                break;
        }
        p += l.speed;
        if (p > ONE_I) p = ONE_I;
        l.p = p;
    }
}

void MainScene::calculateFrame() {
    // The animation is generated directly from the PS1 trig table. The
    // original OpenBIOS cube model, face normals, and convex hull are unused.
    ++m_frameCounter;
    if (m_frameCounter >= g_shell.m_fps) m_phase = 1;
}

void MainScene::facesSort(unsigned *faces, int count) {
    for (int i = 0; i < count - 1; i++) {
        for (int j = 0; j < count - i - 1; j++) {
            if (m_n[faces[j]] > m_n[faces[j + 1]]) {
                unsigned t = faces[j];
                faces[j] = faces[j + 1];
                faces[j + 1] = t;
            }
        }
    }
}

void MainScene::render() {
    const unsigned parity = g_shell.gpu().getParity();
    auto &ot = m_ots[parity];
    auto &clear = m_clear[parity];
    g_shell.gpu().getNextClear(clear.primitive, m_bg);
    g_shell.gpu().chain(clear);

    // NOVA: a new three-dimensional orbital mechanism, built from animated
    // elliptical paths. Every point is calculated with the PS1's fixed-point
    // trig table and every segment is a native GPU line primitive.
    const unsigned frame = m_frameCounter;
    const unsigned fps = g_shell.m_fps;
    const unsigned reveal = frame < fps ? frame : fps;
    const int pulse = 112 + int((g_shell.m_trig.sin(dcToAngle(int((frame * 13) & 2047))).raw() * 20) >> 24);
    const psyqo::Color cyan = m_fg;
    const psyqo::Color dim = lerp(m_bg, cyan, 88);
    unsigned n = 0;

    // Three tilted orbital planes rotate at different rates. The changing
    // radii and tilt make a layered kinetic sculpture rather than a rotating
    // stock primitive.
    for (unsigned ring = 0; ring < 3; ++ring) {
        const int radius = int(66 + ring * 22);
        const int tilt = int(28 + ring * 18);
        const int phase = int((frame * (ring == 0 ? 9 : ring == 1 ? -6 : 4) + ring * 410) & 2047);
        psyqo::Vertex points[33];
        for (unsigned i = 0; i <= 32; ++i) {
            const int angle = int((i * 64 + phase) & 2047);
            const Fixed sn = g_shell.m_trig.sin(dcToAngle(angle));
            const Fixed cs = g_shell.m_trig.cos(dcToAngle(angle));
            const int x = int((cs.raw() * radius) >> 24);
            const int sy = int((sn.raw() * radius) >> 24);
            int y = sy;
            if (ring == 1) y = (sy * tilt) / 100 + int((cs.raw() * radius * 42) >> 24) / 100;
            if (ring == 2) y = (sy * tilt) / 100 - int((cs.raw() * radius * 58) >> 24) / 100;
            // A mild perspective breathing effect sells depth without relying
            // on unsupported GPU features.
            const int zoom = 100 + int((sn.raw() * 7) >> 24);
            points[i].x = int16_t(320 + (x * zoom) / 100);
            points[i].y = int16_t(240 + (y * zoom) / 100);
        }
        for (unsigned i = 0; i < 32; ++i) {
            auto &line = m_novaFrags[parity][n++];
            line.primitive.setColor(ring == 1 ? cyan : dim);
            line.primitive.pointA = points[i];
            line.primitive.pointB = points[i + 1];
            ot.insert(line, 12 + ring);
        }
    }

    // Central twelve-point energy lattice. The six crossing axes fold inward
    // during the reveal, then orbit around the core.
    const int core = 22 + int((g_shell.m_trig.sin(dcToAngle(int((frame * 11) & 2047))).raw() * 8) >> 24);
    for (unsigned i = 0; i < 12; ++i) {
        const int angle = int((i * 171 + frame * 5) & 2047);
        const Fixed sn = g_shell.m_trig.sin(dcToAngle(angle));
        const Fixed cs = g_shell.m_trig.cos(dcToAngle(angle));
        const int x = int((cs.raw() * core) >> 24);
        const int y = int((sn.raw() * core) >> 24);
        auto &line = m_novaFrags[parity][n++];
        line.primitive.setColor(i & 1 ? cyan : c_white);
        line.primitive.pointA = {int16_t(320 - x), int16_t(240 - y)};
        line.primitive.pointB = {int16_t(320 + x), int16_t(240 + y)};
        ot.insert(line, 2);
    }

    // Fine radial rays flare outward as the logo assembles. Their lengths
    // settle after the first second, leaving the orbital emblem in motion.
    for (unsigned i = 0; i < 8; ++i) {
        const int angle = int((i * 256 + frame * 3) & 2047);
        const Fixed sn = g_shell.m_trig.sin(dcToAngle(angle));
        const Fixed cs = g_shell.m_trig.cos(dcToAngle(angle));
        const int inner = 108;
        const int outer = inner + int(reveal * 34 / fps);
        auto &line = m_novaFrags[parity][n++];
        line.primitive.setColor(dim);
        line.primitive.pointA = {int16_t(320 + ((cs.raw() * inner) >> 24)),
                                 int16_t(240 + ((sn.raw() * inner) >> 24))};
        line.primitive.pointB = {int16_t(320 + ((cs.raw() * outer) >> 24)),
                                 int16_t(240 + ((sn.raw() * outer) >> 24))};
        ot.insert(line, 20);
    }

    // NOVA wordmark, drawn as native PS1 line primitives and revealed only
    // after the central energy lattice has formed.
    static constexpr int16_t logoLines[12][4] = {
        {0, 0, 0, 36}, {0, 0, 22, 36}, {22, 0, 22, 36},
        {34, 0, 56, 0}, {56, 0, 56, 36}, {56, 36, 34, 36}, {34, 36, 34, 0},
        {68, 0, 79, 36}, {79, 36, 90, 0},
        {102, 36, 108, 0}, {108, 0, 124, 36}, {106, 24, 120, 24},
    };
    const unsigned logoStart = fps * 3 / 4;
    const unsigned logoElapsed = frame > logoStart ? frame - logoStart : 0;
    const unsigned visibleStrokes = logoElapsed >= fps / 2 ? 12 : logoElapsed * 12 / (fps / 2 ? fps / 2 : 1);
    for (unsigned i = 0; i < visibleStrokes; ++i) {
        auto &line = m_logoFrags[parity][i];
        line.primitive.setColor(c_white);
        line.primitive.pointA = {int16_t(258 + logoLines[i][0]), int16_t(174 + logoLines[i][1])};
        line.primitive.pointB = {int16_t(258 + logoLines[i][2]), int16_t(174 + logoLines[i][3])};
        ot.insert(line, 0);
    }

    g_shell.gpu().chain(ot);
}

void MainScene::frame() {
    unsigned fps = g_shell.m_fps;

    // Once the disc checker confirms a bootable data disc, let the NOVA
    // animation finish its intro, play the outro, fade to true black, and only
    // then return control to the BIOS boot path. Audio CDs are not booted.
    if (m_scheduleBoot && m_phase != 0) {
        int bootFrames = m_bootFrames++;
        if (bootFrames == 0) {
            startLerp(LERP_TO_SUCCESS);
            m_xRotAccel = m_yRotAccel = m_zRotAccel = fixedRaw(2503);
        } else if (bootFrames == (int)fps) {
            g_shell.m_sound.scheduleOutro();
            startLerp(LERP_TO_OUTRO);
        } else if (bootFrames == (int)(fps * 2)) {
            startLerp(LERP_TO_BLACK);
        } else if (bootFrames == (int)(fps * 4)) {
            g_shell.requestBoot();  // does not return
        }
    }

    applyLerps();
    calculateFrame();

    bool isError = g_shell.m_checker.isError();
    bool isSuccess = g_shell.m_checker.isSuccess();
    if (isError && !m_wasError) {
        m_wasError = true;
        g_shell.m_sound.scheduleError();
        startLerp(LERP_TO_ERROR);
        pcsx_message("Invalid disc inserted, or no disc.\nUse File->Open ISO to insert a valid PlayStation disc.");
    } else if (isSuccess && !m_wasSuccess) {
        m_wasSuccess = true;
        if (!g_shell.m_checker.isAudio()) {
            // No confirmation or menu: the disc starts automatically after
            // the complete animation/outro/fade sequence.
            m_scheduleBoot = 1;
        } else {
            // Audio CDs are not executable game discs; keep NOVA idling.
        }
    } else if (!isError && m_wasError) {
        m_wasError = false;
        g_shell.m_sound.scheduleIdle();
        startLerp(LERP_TO_IDLE);
    }

    render();
}

int main() {
    if (syscall_setjmp(&g_shell.m_exitJmpBuf) == 0) {
        return g_shell.run();  // runs the frame loop; only escapes via longjmp
    }
    // Reached after requestBoot() longjmps here: the shell is done, return so
    // the BIOS continues booting the disc.
    return 0;
}

// Entered from crt0.s. Runs the static constructors psyqo's crt0 would have
// run, then returns main()'s result to the BIOS.
typedef void (*InitFunc)();
extern "C" InitFunc __preinit_array_start[] __attribute__((weak));
extern "C" InitFunc __preinit_array_end[] __attribute__((weak));
extern "C" InitFunc __init_array_start[] __attribute__((weak));
extern "C" InitFunc __init_array_end[] __attribute__((weak));

extern "C" int shelloStart() {
    for (InitFunc *f = __preinit_array_start; f < __preinit_array_end; f++) {
        if (*f) (*f)();
    }
    for (InitFunc *f = __init_array_start; f < __init_array_end; f++) {
        if (*f) (*f)();
    }
    return main();
}
