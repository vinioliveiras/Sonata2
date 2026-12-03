/*
 * sonata-motion: the curves and shapes of Sonata's window animations -- the
 * genie (sonata-genie.hpp), the open / close pop and zoom (sonata-resize.cpp).
 * Plain C++, no Wayfire: wayfire-plugin/tests/motion-test.cpp checks them
 * without a compositor.
 *
 * Vini (2026-12): the genie and the windows' bounce should feel like
 * WacOS's (macOS on Windows). WacOS's licence lets its code be read, not
 * reused, so nothing here comes from it: the shapes and numbers are
 * Sonata's own, aimed at the same feel -- macOS's timing curve, a genie that
 * takes about half a second and pours into the Dock bottom first, and a
 * window that opens with a light settle, not a wobble.
 */
#pragma once

#include <algorithm>
#include <cmath>

namespace sonata_motion
{
inline double clamp01(double x)
{
    return std::clamp(x, 0.0, 1.0);
}

inline double lerp(double a, double b, double t)
{
    return a + (b - a) * t;
}

/** Slow in and out over [0, 1]: half a cosine (no corner at either end). */
inline double sine_in_out(double x)
{
    return (1 - std::cos(M_PI * clamp01(x))) / 2;
}

/** Quick start, slow landing: 1 - (1 - x)^3. */
inline double cubic_out(double x)
{
    double u = 1 - clamp01(x);
    return 1 - u * u * u;
}

/** A CSS-style cubic-bezier(x1, y1, x2, y2) at time t: the curve's x is
 * solved for t (Newton's method, bisection when it strays), its y returned. */
inline double cubic_bezier(double t, double x1, double y1, double x2, double y2)
{
    if (t <= 0)
    {
        return 0;
    }

    if (t >= 1)
    {
        return 1;
    }

    auto coord = [] (double s, double a, double b)
    {
        double r = 1 - s;
        return 3 * r * r * s * a + 3 * r * s * s * b + s * s * s;
    };
    auto slope = [] (double s, double a, double b)
    {
        double r = 1 - s;
        return 3 * r * r * a + 6 * r * s * (b - a) + 3 * s * s * (1 - b);
    };
    double s = t;
    for (int i = 0; i < 8; i++)
    {
        double err = coord(s, x1, x2) - t, d = slope(s, x1, x2);
        if (std::abs(err) < 1e-7)
        {
            return coord(s, y1, y2);
        }

        if (std::abs(d) < 1e-6)
        {
            break;
        }

        s -= err / d;
    }

    double lo = 0, hi = 1;
    s = t;
    for (int i = 0; i < 60; i++)
    {
        double x = coord(s, x1, x2);
        if (std::abs(x - t) < 1e-9)
        {
            break;
        }

        (x < t ? lo : hi) = s;
        s = (lo + hi) / 2;
    }

    return coord(s, y1, y2);
}

/** macOS's own timing curve (Core Animation's default timing function,
 * cubic-bezier(0.25, 0.1, 0.25, 1) in Apple's documentation): it leaves at
 * once and lands softly. */
inline double mac_ease(double t)
{
    return cubic_bezier(t, 0.25, 0.1, 0.25, 1.0);
}

/* ---------------------------------------------------------------- genie */

/** How long the genie takes (ms). macOS's is about half a second; Sonata's
 * was 269 ms, and the window was gone before the eye could follow it. */
constexpr int GENIE_MS = 500;
/** Share of the way over which the window's lower part narrows to the
 * Dock's width before it all slides in (the genie's first stage). */
constexpr double GENIE_FUNNEL = 0.45;
/** How much later the top row leaves than the bottom one (share of the
 * way): the bottom pours in first, the top follows. */
constexpr double GENIE_LAG = 0.4;
/** The window fades out over the last part of the way, into the icon. */
constexpr double GENIE_FADE_FROM = 0.82;

struct rect_t
{
    double x, y, w, h;
};

struct point_t
{
    double x, y;
};

/** Where the genie is at time t (0..1, linear): 0 = the window, 1 = in the
 * Dock. Minimizing follows macOS's curve; restoring leaves the Dock at
 * speed and lands softly on the window (the curve mirrored). A restore
 * reversed halfway keeps its own curve: no jump. */
inline double genie_progress(double t, bool restoring)
{
    return restoring ? 1 - mac_ease(1 - clamp01(t)) : mac_ease(clamp01(t));
}

/** How far row v (0 = the window's edge away from the Dock, 1 = the edge
 * nearest it) has travelled toward its place in the Dock at progress p. */
inline double genie_row_travel(double v, double p)
{
    double start = GENIE_LAG * (1 - clamp01(v));
    return sine_in_out((p - start) / (1 - start));
}

/** The genie with the Dock below the window ("down" is toward the Dock):
 * where the window's point (u, v) is at progress p (u: 0..1 across, v: 0..1
 * from the edge away from the Dock to the edge nearest it). Each row slides
 * to its row of the slot, the lower ones first; the window's sides follow a
 * funnel, an S from the window's width high up to the slot's width at the
 * slot, which closes in during the first stage. */
inline point_t genie_point_down(rect_t win, rect_t slot, double u, double v, double p)
{
    p = clamp01(p);
    double y = lerp(win.y + v * win.h, slot.y + v * slot.h, genie_row_travel(v, p));
    double depth = slot.y - win.y;
    double s = depth > 1 ? sine_in_out((y - win.y) / depth) : 1.0;  // (the slot level with the window's top: all of it)
    double k = s * sine_in_out(p / GENIE_FUNNEL);
    double left = lerp(win.x, slot.x, k), width = lerp(win.w, slot.w, k);
    return {left + u * width, y};
}

inline double genie_alpha(double p)
{
    return 1 - sine_in_out((p - GENIE_FADE_FROM) / (1 - GENIE_FADE_FROM));
}

/** The screen edge the Dock (the genie's target) is on. */
enum class edge_t
{
    bottom, top, left, right,
};

/** The edge nearest the target's centre (cx, cy) on a w x h output: the
 * output cut along its diagonals. */
inline edge_t dock_edge(double cx, double cy, double w, double h)
{
    double y2 = cy * w / h;
    if (cx < y2)
    {
        return (cx < w - y2) ? edge_t::left : edge_t::bottom;
    }

    return (cx > w - y2) ? edge_t::right : edge_t::top;
}

/** A rectangle seen with the Dock below it (genie_point_down's frame). */
inline rect_t to_down(rect_t r, edge_t e)
{
    switch (e)
    {
      case edge_t::bottom:
        return r;
      case edge_t::top:
        return {r.x, -(r.y + r.h), r.w, r.h};
      case edge_t::left:
        return {r.y, -(r.x + r.w), r.h, r.w};
      case edge_t::right:
        return {r.y, r.x, r.h, r.w};
    }

    return r;
}

/** A point of that frame back on the screen. */
inline point_t from_down(point_t q, edge_t e)
{
    switch (e)
    {
      case edge_t::bottom:
        return q;
      case edge_t::top:
        return {q.x, -q.y};
      case edge_t::left:
        return {-q.y, q.x};
      case edge_t::right:
        return {q.y, q.x};
    }

    return q;
}

/** Which point of the window's picture (x across, y down, both 0..1) that
 * frame's (u, v) is. */
inline point_t picture_point(double u, double v, edge_t e)
{
    switch (e)
    {
      case edge_t::bottom:
        return {u, v};
      case edge_t::top:
        return {u, 1 - v};
      case edge_t::left:
        return {1 - v, u};
      case edge_t::right:
        return {v, u};
    }

    return {u, v};
}

/** The genie on the screen, the Dock on edge e: where the point (u, v) of
 * genie_point_down's frame is at progress p (picture_point says which point
 * of the window's picture that is). */
inline point_t genie_point(rect_t win, rect_t slot, edge_t e, double u, double v, double p)
{
    return from_down(genie_point_down(to_down(win, e), to_down(slot, e), u, v, p), e);
}

/* ---------------------------------------------------- open, close, zoom */

/** A window opening: from POP_FROM of its size and clear, it grows to its
 * size with the lightest settle -- a hair past it, back in the same breath
 * -- and is opaque by POP_FADE_PART. (It went from 92% to 102% in 360 ms
 * before: a wobble next to macOS's.) */
constexpr int POP_MS = 250;
constexpr double POP_FROM = 0.96;
constexpr double POP_FADE_PART = 0.4;
/** Closing: a little smaller (to CLOSE_TO) and gone, in the first
 * CLOSE_PART of POP_MS (~200 ms), quick at first. */
constexpr double CLOSE_PART = 0.8;
constexpr double CLOSE_TO = 0.975;

/** The opening window's scale at t (0..1): a damped spring with one swing
 * over the time, 1 - A e^(-6t) cos(2 pi t) -- past 1 by ~0.2% at mid-way,
 * settled at the end. */
inline double pop_scale(double t)
{
    if (t >= 1)
    {
        return 1;
    }

    t = std::max(0.0, t);
    return 1 - (1 - POP_FROM) * std::exp(-6 * t) * std::cos(2 * M_PI * t);
}

inline double pop_alpha(double t)
{
    return clamp01(t / POP_FADE_PART);
}

/** The closing window: scale and opacity at t (0..1 of POP_MS). */
inline double close_progress(double t)
{
    return cubic_out(t / CLOSE_PART);
}

inline double close_scale(double t)
{
    return lerp(1, CLOSE_TO, close_progress(t));
}

inline double close_alpha(double t)
{
    return 1 - close_progress(t);
}

/** Zoom (maximize and back): the window's frame goes to its new place
 * quick at first and lands softly, without going past it. */
constexpr int ZOOM_MS = 260;

inline double zoom_lerp(double a, double b, double t)
{
    return lerp(a, b, cubic_out(t));
}
}
