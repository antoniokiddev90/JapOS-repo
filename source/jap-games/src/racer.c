#include <errno.h>
#include <math.h>
#include <string.h>
#include <GL/gl.h>
#include "common.h"

#define WIN_W 800
#define WIN_H 560
#define SAMPLES 256
#define OPPONENTS 5
#define LAPS 3
#define TRACK_HALF 7.0f

#define ST_READY 0
#define ST_COUNTDOWN 1
#define ST_RACE 2
#define ST_PAUSED 3
#define ST_FINISH 4

struct opponent {
    float s;
    float lateral;
    float speed;
    float target_speed;
    float x;
    float z;
    float heading;
    int color;
};

static const float control_x[10] = {0, 70, 125, 140, 95, 40, -30, -95, -135, -80};
static const float control_z[10] = {-110, -105, -60, 5, 55, 80, 95, 70, 10, -65};
static float sample_x[SAMPLES];
static float sample_z[SAMPLES];
static float sample_len[SAMPLES];
static float track_length;

static gui_t *gui;
static int win;
static gui_gl_t *gl;
static int state;
static int paused_from;
static float car_x;
static float car_z;
static float heading;
static float speed;
static float progress;
static int nearest;
static int lap;
static float race_time;
static float lap_time;
static float best_lap;
static float countdown;
static int position;
static int score;
static int off_track;
static struct opponent opponents[OPPONENTS];
static long key_until[4];

static float wrap_angle(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

static void build_track(void) {
    int i;
    int seg;
    track_length = 0.0f;
    for (i = 0; i < SAMPLES; i++) {
        float t = (float)i / (float)SAMPLES * 10.0f;
        float f = t - floorf(t);
        int p1 = (int)floorf(t) % 10;
        int p0 = (p1 + 9) % 10;
        int p2 = (p1 + 1) % 10;
        int p3 = (p1 + 2) % 10;
        float f2 = f * f;
        float f3 = f2 * f;
        sample_x[i] = 0.5f * ((2.0f * control_x[p1]) +
                              (-control_x[p0] + control_x[p2]) * f +
                              (2.0f * control_x[p0] - 5.0f * control_x[p1] +
                               4.0f * control_x[p2] - control_x[p3]) * f2 +
                              (-control_x[p0] + 3.0f * control_x[p1] -
                               3.0f * control_x[p2] + control_x[p3]) * f3);
        sample_z[i] = 0.5f * ((2.0f * control_z[p1]) +
                              (-control_z[p0] + control_z[p2]) * f +
                              (2.0f * control_z[p0] - 5.0f * control_z[p1] +
                               4.0f * control_z[p2] - control_z[p3]) * f2 +
                              (-control_z[p0] + 3.0f * control_z[p1] -
                               3.0f * control_z[p2] + control_z[p3]) * f3);
    }
    for (i = 0; i < SAMPLES; i++) {
        int n = (i + 1) % SAMPLES;
        float dx = sample_x[n] - sample_x[i];
        float dz = sample_z[n] - sample_z[i];
        sample_len[i] = sqrtf(dx * dx + dz * dz);
        track_length += sample_len[i];
    }
    (void)seg;
}

static void track_point(float s, float lateral, float *x, float *z,
                        float *head) {
    float wrapped = fmodf(s, track_length);
    float acc = 0.0f;
    int i = 0;
    float frac;
    float dx;
    float dz;
    float len;
    if (wrapped < 0.0f) wrapped += track_length;
    while (i < SAMPLES - 1 && acc + sample_len[i] < wrapped) {
        acc += sample_len[i];
        i++;
    }
    frac = sample_len[i] > 0.0f ? (wrapped - acc) / sample_len[i] : 0.0f;
    dx = sample_x[(i + 1) % SAMPLES] - sample_x[i];
    dz = sample_z[(i + 1) % SAMPLES] - sample_z[i];
    len = sqrtf(dx * dx + dz * dz);
    if (len < 0.001f) len = 1.0f;
    *x = sample_x[i] + dx * frac + (-dz / len) * lateral;
    *z = sample_z[i] + dz * frac + (dx / len) * lateral;
    *head = atan2f(dx, dz);
}

static int find_nearest(float x, float z, int hint) {
    int best = hint;
    float best_dist = 1.0e18f;
    int k;
    for (k = -40; k <= 80; k++) {
        int i = ((hint + k) % SAMPLES + SAMPLES) % SAMPLES;
        float dx = sample_x[i] - x;
        float dz = sample_z[i] - z;
        float d = dx * dx + dz * dz;
        if (d < best_dist) {
            best_dist = d;
            best = i;
        }
    }
    return best;
}

static float sample_s(int index) {
    float acc = 0.0f;
    int i;
    for (i = 0; i < index; i++) acc += sample_len[i];
    return acc;
}

static void reset_race(void) {
    int i;
    static const float opp_speed[OPPONENTS] = {30.5f, 29.0f, 31.5f, 28.0f,
                                               27.0f};
    build_track();
    track_point(-14.0f, 2.5f, &car_x, &car_z, &heading);
    speed = 0.0f;
    nearest = find_nearest(car_x, car_z, 0);
    progress = -14.0f;
    lap = 1;
    race_time = 0.0f;
    lap_time = 0.0f;
    best_lap = 0.0f;
    countdown = 3.2f;
    position = OPPONENTS + 1;
    score = 0;
    off_track = 0;
    for (i = 0; i < OPPONENTS; i++) {
        opponents[i].s = -6.0f - (float)(i / 2) * 9.0f;
        opponents[i].lateral = (i % 2 == 0) ? -2.8f : 2.8f;
        opponents[i].speed = 0.0f;
        opponents[i].target_speed = opp_speed[i];
        opponents[i].color = i;
        track_point(opponents[i].s, opponents[i].lateral, &opponents[i].x,
                    &opponents[i].z, &opponents[i].heading);
    }
    state = ST_READY;
}

static void compute_position(void) {
    int i;
    int ahead = 0;
    for (i = 0; i < OPPONENTS; i++)
        if (opponents[i].s > progress) ahead++;
    position = ahead + 1;
}

static void update(float dt, int throttle, int brake, int steer) {
    int i;
    float max_speed;
    float prev_progress;
    if (state == ST_COUNTDOWN) {
        countdown -= dt;
        if (countdown <= 0.0f) {
            state = ST_RACE;
            jg_beep("jap-racer", 880.0, 120);
        }
        return;
    }
    if (state != ST_RACE) return;
    race_time += dt;
    lap_time += dt;
    {
        int found = find_nearest(car_x, car_z, nearest);
        float dx = sample_x[found] - car_x;
        float dz = sample_z[found] - car_z;
        float dist = sqrtf(dx * dx + dz * dz);
        float s_now = sample_s(found);
        float s_prev = sample_s(nearest);
        float delta = s_now - s_prev;
        if (delta > track_length / 2.0f) delta -= track_length;
        if (delta < -track_length / 2.0f) delta += track_length;
        prev_progress = progress;
        progress += delta;
        nearest = found;
        off_track = dist > TRACK_HALF;
        if (dist > 20.0f) {
            car_x += dx / dist * (dist - 20.0f);
            car_z += dz / dist * (dist - 20.0f);
            speed *= 0.72f;
        }
        if (prev_progress < (float)lap * track_length &&
            progress >= (float)lap * track_length) {
            if (best_lap == 0.0f || lap_time < best_lap) best_lap = lap_time;
            lap_time = 0.0f;
            lap++;
            jg_beep("jap-racer", 988.0, 100);
            if (lap > LAPS) {
                compute_position();
                score = (OPPONENTS + 2 - position) * 1000 +
                        (int)(600.0f - race_time > 0.0f
                                  ? (600.0f - race_time) * 2.0f
                                  : 0.0f);
                state = ST_FINISH;
                jg_beep("jap-racer", position <= 3 ? 1175.0 : 330.0, 120);
                return;
            }
        }
    }
    max_speed = off_track ? 17.0f : 44.0f;
    if (throttle) speed += 15.0f * dt;
    else speed -= 4.0f * dt;
    if (brake) {
        if (speed > 1.0f) speed -= 26.0f * dt;
        else speed -= 8.0f * dt;
    }
    if (off_track && speed > max_speed) speed -= 18.0f * dt;
    speed = jg_clampf(speed, -10.0f, max_speed + 4.0f);
    if (speed > max_speed && !off_track) speed = max_speed;
    heading += (float)steer * dt * 1.55f *
               jg_clampf(fabsf(speed) / 16.0f, 0.0f, 1.0f) *
               (speed < 0.0f ? -1.0f : 1.0f);
    car_x += sinf(heading) * speed * dt;
    car_z += cosf(heading) * speed * dt;
    for (i = 0; i < OPPONENTS; i++) {
        struct opponent *o = &opponents[i];
        float dx;
        float dy;
        float dist;
        float curve_slow = 1.0f;
        float ahead_x;
        float ahead_z;
        float ahead_head;
        float here_head;
        float turn;
        track_point(o->s + 34.0f, 0.0f, &ahead_x, &ahead_z, &ahead_head);
        track_point(o->s, 0.0f, &ahead_x, &ahead_z, &here_head);
        turn = fabsf(wrap_angle(ahead_head - here_head));
        if (turn > 0.55f) curve_slow = 0.68f;
        else if (turn > 0.32f) curve_slow = 0.84f;
        if (o->speed < o->target_speed * curve_slow)
            o->speed += 11.0f * dt;
        else
            o->speed -= 16.0f * dt;
        o->s += o->speed * dt;
        o->lateral += sinf(o->s * 0.011f + (float)i * 1.7f) * 0.55f * dt;
        o->lateral = jg_clampf(o->lateral, -4.2f, 4.2f);
        track_point(o->s, o->lateral, &o->x, &o->z, &o->heading);
        dx = car_x - o->x;
        dy = car_z - o->z;
        dist = sqrtf(dx * dx + dy * dy);
        if (dist < 3.4f && dist > 0.01f) {
            car_x += dx / dist * (3.4f - dist);
            car_z += dy / dist * (3.4f - dist);
            if (speed > o->speed) speed = o->speed * 0.92f;
            jg_beep("jap-racer", 140.0, 60);
        }
    }
    compute_position();
}

static void ai_input(int *throttle, int *brake, int *steer) {
    float look = 16.0f + fabsf(speed) * 0.85f;
    float tx;
    float tz;
    float thead;
    float want;
    float diff;
    track_point(progress + look, 0.0f, &tx, &tz, &thead);
    want = atan2f(tx - car_x, tz - car_z);
    diff = wrap_angle(want - heading);
    *steer = diff > 0.045f ? 1 : diff < -0.045f ? -1 : 0;
    *throttle = 1;
    *brake = 0;
    if (fabsf(diff) > 0.62f && speed > 25.0f) {
        *throttle = 0;
        *brake = 1;
    } else if (fabsf(diff) > 0.38f && speed > 33.0f) {
        *throttle = 0;
    }
}

static void quad3(float x1, float y1, float z1, float x2, float y2, float z2,
                  float x3, float y3, float z3, float x4, float y4,
                  float z4, float r, float g, float b) {
    glColor3f(r, g, b);
    glVertex3f(x1, y1, z1);
    glVertex3f(x2, y2, z2);
    glVertex3f(x3, y3, z3);
    glVertex3f(x4, y4, z4);
}

static void draw_box(float x, float y, float z, float head, float w,
                     float h, float len, float r, float g, float b) {
    float s = sinf(head);
    float c = cosf(head);
    float fx = s;
    float fz = c;
    float rx = c;
    float rz = -s;
    float hw = w / 2.0f;
    float hl = len / 2.0f;
    float x1 = x + fx * hl - rx * hw;
    float z1 = z + fz * hl - rz * hw;
    float x2 = x + fx * hl + rx * hw;
    float z2 = z + fz * hl + rz * hw;
    float x3 = x - fx * hl + rx * hw;
    float z3 = z - fz * hl + rz * hw;
    float x4 = x - fx * hl - rx * hw;
    float z4 = z - fz * hl - rz * hw;
    glBegin(GL_QUADS);
    quad3(x1, y + h, z1, x2, y + h, z2, x3, y + h, z3, x4, y + h, z4, r, g,
          b);
    quad3(x4, y, z4, x3, y, z3, x3, y + h, z3, x4, y + h, z4, r * 0.62f,
          g * 0.62f, b * 0.62f);
    quad3(x2, y, z2, x1, y, z1, x1, y + h, z1, x2, y + h, z2, r * 0.78f,
          g * 0.78f, b * 0.78f);
    quad3(x1, y, z1, x4, y, z4, x4, y + h, z4, x1, y + h, z1, r * 0.7f,
          g * 0.7f, b * 0.7f);
    quad3(x3, y, z3, x2, y, z2, x2, y + h, z2, x3, y + h, z3, r * 0.7f,
          g * 0.7f, b * 0.7f);
    glEnd();
}

static void draw_car(float x, float z, float head, float r, float g,
                     float b) {
    float s = sinf(head);
    float c = cosf(head);
    draw_box(x, 0.28f, z, head, 1.9f, 0.55f, 4.2f, r, g, b);
    draw_box(x - s * 0.25f, 0.83f, z - c * 0.25f, head, 1.55f, 0.52f, 2.0f,
             0.12f, 0.16f, 0.24f);
    draw_box(x + s * 1.45f - c * 0.82f, 0.05f, z + c * 1.45f + s * 0.82f,
             head, 0.42f, 0.55f, 0.8f, 0.05f, 0.05f, 0.06f);
    draw_box(x + s * 1.45f + c * 0.82f, 0.05f, z + c * 1.45f - s * 0.82f,
             head, 0.42f, 0.55f, 0.8f, 0.05f, 0.05f, 0.06f);
    draw_box(x - s * 1.45f - c * 0.82f, 0.05f, z - c * 1.45f + s * 0.82f,
             head, 0.42f, 0.55f, 0.8f, 0.05f, 0.05f, 0.06f);
    draw_box(x - s * 1.45f + c * 0.82f, 0.05f, z - c * 1.45f - s * 0.82f,
             head, 0.42f, 0.55f, 0.8f, 0.05f, 0.05f, 0.06f);
    draw_box(x - s * 2.05f, 1.0f, z - c * 2.05f, head, 2.0f, 0.14f, 0.45f,
             r * 0.8f, g * 0.8f, b * 0.8f);
}

static void draw_scene(void) {
    int i;
    float cam_x = car_x - sinf(heading) * 11.5f;
    float cam_z = car_z - cosf(heading) * 11.5f;
    static const float opp_colors[OPPONENTS][3] = {
        {0.9f, 0.2f, 0.2f}, {0.95f, 0.75f, 0.1f}, {0.65f, 0.3f, 0.9f},
        {0.95f, 0.45f, 0.1f}, {0.9f, 0.9f, 0.92f},
    };
    glClearColor(0.42f, 0.68f, 0.92f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glRotatef(13.0f, 1.0f, 0.0f, 0.0f);
    glRotatef(-heading * 57.29578f, 0.0f, 1.0f, 0.0f);
    glTranslatef(-cam_x, -5.2f, -cam_z);
    glBegin(GL_QUADS);
    quad3(-260, -0.05f, -260, 260, -0.05f, -260, 260, -0.05f, 260, -260,
          -0.05f, 260, 0.24f, 0.58f, 0.28f);
    for (i = 0; i < SAMPLES; i++) {
        int n = (i + 1) % SAMPLES;
        float dx = sample_x[n] - sample_x[i];
        float dz = sample_z[n] - sample_z[i];
        float len = sqrtf(dx * dx + dz * dz);
        float nx = -dz / len;
        float nz = dx / len;
        float shade = (i & 8) ? 0.30f : 0.27f;
        quad3(sample_x[i] - nx * TRACK_HALF, 0, sample_z[i] - nz * TRACK_HALF,
              sample_x[i] + nx * TRACK_HALF, 0,
              sample_z[i] + nz * TRACK_HALF,
              sample_x[n] + nx * TRACK_HALF, 0,
              sample_z[n] + nz * TRACK_HALF,
              sample_x[n] - nx * TRACK_HALF, 0,
              sample_z[n] - nz * TRACK_HALF, shade, shade, shade + 0.03f);
        if ((i & 3) == 0) {
            float r = (i & 8) ? 0.88f : 0.92f;
            float g = (i & 8) ? 0.16f : 0.92f;
            float b = (i & 8) ? 0.16f : 0.92f;
            quad3(sample_x[i] - nx * (TRACK_HALF + 0.7f), 0.02f,
                  sample_z[i] - nz * (TRACK_HALF + 0.7f),
                  sample_x[i] - nx * TRACK_HALF, 0.02f,
                  sample_z[i] - nz * TRACK_HALF,
                  sample_x[n] - nx * TRACK_HALF, 0.02f,
                  sample_z[n] - nz * TRACK_HALF,
                  sample_x[n] - nx * (TRACK_HALF + 0.7f), 0.02f,
                  sample_z[n] - nz * (TRACK_HALF + 0.7f), r, g, b);
            quad3(sample_x[i] + nx * TRACK_HALF, 0.02f,
                  sample_z[i] + nz * TRACK_HALF,
                  sample_x[i] + nx * (TRACK_HALF + 0.7f), 0.02f,
                  sample_z[i] + nz * (TRACK_HALF + 0.7f),
                  sample_x[n] + nx * (TRACK_HALF + 0.7f), 0.02f,
                  sample_z[n] + nz * (TRACK_HALF + 0.7f),
                  sample_x[n] + nx * TRACK_HALF, 0.02f,
                  sample_z[n] + nz * TRACK_HALF, r, g, b);
        }
        if ((i % 12) < 6) {
            quad3(sample_x[i] - nx * 0.18f, 0.03f, sample_z[i] - nz * 0.18f,
                  sample_x[i] + nx * 0.18f, 0.03f, sample_z[i] + nz * 0.18f,
                  sample_x[n] + nx * 0.18f, 0.03f, sample_z[n] + nz * 0.18f,
                  sample_x[n] - nx * 0.18f, 0.03f, sample_z[n] - nz * 0.18f,
                  0.92f, 0.92f, 0.88f);
        }
    }
    glEnd();
    for (i = 0; i < SAMPLES; i += 9) {
        float x;
        float z;
        float head;
        float side = (i % 18 == 0) ? 15.0f : -15.0f;
        track_point(sample_s(i), side, &x, &z, &head);
        draw_box(x, 0.0f, z, head, 0.7f, 2.2f, 0.7f, 0.42f, 0.28f, 0.16f);
        draw_box(x, 2.0f, z, head, 3.4f, 3.6f, 3.4f, 0.13f, 0.45f, 0.22f);
    }
    {
        float x;
        float z;
        float head;
        track_point(0.0f, -TRACK_HALF - 1.2f, &x, &z, &head);
        draw_box(x, 0.0f, z, head, 0.6f, 6.5f, 0.6f, 0.85f, 0.85f, 0.88f);
        track_point(0.0f, TRACK_HALF + 1.2f, &x, &z, &head);
        draw_box(x, 0.0f, z, head, 0.6f, 6.5f, 0.6f, 0.85f, 0.85f, 0.88f);
        track_point(0.0f, 0.0f, &x, &z, &head);
        draw_box(x, 6.2f, z, head, TRACK_HALF * 2.0f + 3.0f, 1.1f, 0.6f,
                 0.12f, 0.14f, 0.2f);
    }
    for (i = 0; i < OPPONENTS; i++)
        draw_car(opponents[i].x, opponents[i].z, opponents[i].heading,
                 opp_colors[i][0], opp_colors[i][1], opp_colors[i][2]);
    draw_car(car_x, car_z, heading, 0.12f, 0.42f, 0.95f);
}

static void draw_hud(void) {
    char line[192];
    gui_fill_rect(gui, win, 0, 0, WIN_W, 58, GUI_RGBA(8, 12, 22, 215));
    gui_text(gui, win, 16, 8, 2, GUI_WHITE, "Jap Racer 3D");
    snprintf(line, sizeof(line), "Lap %d/%d   Pos %d/%d   %d km/h",
             lap > LAPS ? LAPS : lap, LAPS, position, OPPONENTS + 1,
             (int)(fabsf(speed) * 3.6f));
    gui_text(gui, win, 16, 38, 1, GUI_RGB(203, 213, 225), line);
    snprintf(line, sizeof(line), "Time %d:%02d   Best lap %s",
             (int)race_time / 60, (int)race_time % 60,
             best_lap > 0.0f ? "" : "--");
    gui_text(gui, win, 330, 14, 1, GUI_RGB(203, 213, 225), line);
    if (best_lap > 0.0f) {
        snprintf(line, sizeof(line), "%d:%02d", (int)best_lap / 60,
                 (int)best_lap % 60);
        gui_text(gui, win, 470, 14, 1, GUI_RGB(203, 213, 225), line);
    }
    if (off_track && state == ST_RACE)
        gui_text(gui, win, 330, 34, 1, GUI_RGB(250, 204, 21), "Off track!");
    gui_round_rect(gui, win, WIN_W - 196, 10, 88, 36, 8,
                   GUI_RGB(38, 48, 68), GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, WIN_W - 152, 20, 1, GUI_WHITE,
                   state == ST_PAUSED ? "Resume" : "Pause");
    gui_round_rect(gui, win, WIN_W - 100, 10, 88, 36, 8,
                   GUI_RGB(38, 48, 68), GUI_RGB(71, 85, 105));
    jg_text_center(gui, win, WIN_W - 56, 20, 1, GUI_WHITE, "Restart");
    if (state == ST_READY)
        jg_overlay(gui, win, WIN_W, WIN_H, "Jap Racer 3D",
                   "3 laps against 5 rivals. Finish on the podium to win.",
                   "Arrows/WASD drive, Space start, P pause, R restart");
    else if (state == ST_COUNTDOWN) {
        snprintf(line, sizeof(line), "%d",
                 countdown > 0.2f ? (int)ceilf(countdown - 0.2f) : 0);
        jg_text_center(gui, win, WIN_W / 2, WIN_H / 2 - 40, 4,
                       GUI_RGB(250, 204, 21), line);
    } else if (state == ST_PAUSED)
        jg_overlay(gui, win, WIN_W, WIN_H, "Paused", "Engines idling",
                   "P or Space to continue");
    else if (state == ST_FINISH) {
        snprintf(line, sizeof(line),
                 "Position %d/%d   Time %d:%02d   Score %d", position,
                 OPPONENTS + 1, (int)race_time / 60, (int)race_time % 60,
                 score);
        jg_overlay(gui, win, WIN_W, WIN_H,
                   position == 1   ? "You Win!"
                   : position <= 3 ? "Podium Finish!"
                                   : "Race Over",
                   line, "Enter or R to race again, Esc to close");
    }
    gui_present_rect(gui, win, 0, 0, WIN_W, WIN_H);
}

static void start_race(void) {
    reset_race();
    state = ST_COUNTDOWN;
}

static void toggle_pause(void) {
    if (state == ST_RACE || state == ST_COUNTDOWN) {
        paused_from = state;
        state = ST_PAUSED;
    } else if (state == ST_PAUSED) {
        state = paused_from;
    } else if (state == ST_READY) {
        state = ST_COUNTDOWN;
    } else {
        start_race();
    }
}

static int handle_key(int key) {
    long now = jg_now_ms();
    if (key == GUI_KEY_ESCAPE) return 1;
    if (key == GUI_KEY_UP || key == 'w' || key == 'W')
        key_until[0] = now + 350;
    else if (key == GUI_KEY_DOWN || key == 's' || key == 'S')
        key_until[1] = now + 350;
    else if (key == GUI_KEY_LEFT || key == 'a' || key == 'A')
        key_until[2] = now + 350;
    else if (key == GUI_KEY_RIGHT || key == 'd' || key == 'D')
        key_until[3] = now + 350;
    else if (key == ' ' || key == GUI_KEY_ENTER) {
        if (state == ST_READY) state = ST_COUNTDOWN;
        else if (state == ST_PAUSED || state == ST_FINISH) toggle_pause();
    } else if (key == 'p' || key == 'P')
        toggle_pause();
    else if (key == 'r' || key == 'R')
        start_race();
    return 0;
}

static int run_selftest(void) {
    int frames = 0;
    jg_audio_muted = 1;
    reset_race();
    state = ST_COUNTDOWN;
    while (state != ST_FINISH && frames < 60 * 600) {
        int throttle = 0;
        int brake = 0;
        int steer = 0;
        if (state == ST_RACE) ai_input(&throttle, &brake, &steer);
        update(1.0f / 60.0f, throttle, brake, steer);
        frames++;
    }
    printf("jap-racer: selftest result=%s position=%d time=%.1f score=%d "
           "track=%.0fm frames=%d\n",
           state == ST_FINISH ? (position <= 3 ? "win" : "lose") : "timeout",
           position, (double)race_time, score, (double)track_length, frames);
    return state == ST_FINISH ? 0 : 1;
}

int main(int argc, char **argv) {
    struct jg_options opt;
    long last;
    int rendered = 0;
    if (jg_parse_options(argc, argv, &opt) < 0) {
        fprintf(stderr, "usage: jap-racer [--selftest] [--frames N] "
                        "[--mute]\n");
        return 1;
    }
    if (opt.help) {
        printf("usage: jap-racer [--selftest] [--frames N] [--mute]\n");
        printf("Arrows/WASD drive, Space start, P pause, R restart, "
               "Esc close\n");
        return 0;
    }
    jg_rng_seed();
    if (opt.selftest) return run_selftest();
    gui = gui_connect("jap-racer");
    if (!gui) {
        fprintf(stderr, "jap-racer: start the window manager first (ui)\n");
        return 1;
    }
    win = gui_create_window(gui, "Jap Racer 3D", WIN_W, WIN_H,
                            JG_ICON_DIR "/jap-racer.png");
    if (win < 0) {
        fprintf(stderr, "jap-racer: cannot create window: %s\n",
                strerror(errno));
        gui_disconnect(gui);
        return 1;
    }
    gl = gui_gl_create(gui, win);
    if (!gl) {
        fprintf(stderr, "jap-racer: cannot create TinyGL context: %s\n",
                strerror(errno));
        gui_destroy_window(gui, win);
        gui_disconnect(gui);
        return 1;
    }
    {
        int w = WIN_W;
        int h = WIN_H;
        gui_gl_size(gl, &w, &h);
        glViewport(0, 0, w, h);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustum(-0.62 * (double)w / (double)h, 0.62 * (double)w / (double)h,
                  -0.62, 0.62, 1.0, 420.0);
        glEnable(GL_DEPTH_TEST);
    }
    reset_race();
    if (opt.frames > 0) state = ST_COUNTDOWN;
    last = jg_now_ms();
    for (;;) {
        struct gui_event event;
        int result = gui_poll_event(gui, &event, 16);
        int drained;
        long now;
        float dt;
        int throttle = 0;
        int brake = 0;
        int steer = 0;
        if (result < 0) break;
        for (drained = 0; result == 1 && drained < 64; drained++) {
            if (event.type == GUI_EV_CLOSE) {
                gui_gl_destroy(gl);
                gui_destroy_window(gui, win);
                gui_disconnect(gui);
                jg_audio_shutdown();
                return 0;
            }
            if (event.type == GUI_EV_KEY && handle_key(event.key)) {
                gui_gl_destroy(gl);
                gui_destroy_window(gui, win);
                gui_disconnect(gui);
                jg_audio_shutdown();
                return 0;
            }
            if (event.type == GUI_EV_MOUSE &&
                event.kind == GUI_MOUSE_DOWN &&
                (event.buttons & GUI_MOUSE_LEFT) && event.y >= 10 &&
                event.y < 46) {
                if (event.x >= WIN_W - 196 && event.x < WIN_W - 108)
                    toggle_pause();
                else if (event.x >= WIN_W - 100 && event.x < WIN_W - 12)
                    start_race();
            }
            if (event.type == GUI_EV_FOCUS && event.kind == 0 &&
                (state == ST_RACE || state == ST_COUNTDOWN))
                toggle_pause();
            result = gui_poll_event(gui, &event, 0);
        }
        now = jg_now_ms();
        dt = (float)(now - last) / 1000.0f;
        last = now;
        if (dt > 0.05f) dt = 0.05f;
        if (opt.frames > 0) {
            if (state == ST_RACE) ai_input(&throttle, &brake, &steer);
            update(1.0f / 60.0f, throttle, brake, steer);
        } else {
            if (now < key_until[0]) throttle = 1;
            if (now < key_until[1]) brake = 1;
            if (now < key_until[2]) steer -= 1;
            if (now < key_until[3]) steer += 1;
            update(dt, throttle, brake, steer);
        }
        draw_scene();
        if (gui_gl_swap_buffers(gl) < 0) {
            fprintf(stderr, "jap-racer: present failed: %s\n",
                    strerror(errno));
            break;
        }
        draw_hud();
        rendered++;
        if (opt.frames > 0 && rendered >= opt.frames) {
            printf("jap-racer: frames=%d state=%d lap=%d position=%d "
                   "speed=%.1f\n",
                   rendered, state, lap, position, (double)speed);
            break;
        }
    }
    gui_gl_destroy(gl);
    gui_destroy_window(gui, win);
    gui_disconnect(gui);
    jg_audio_shutdown();
    return 0;
}
