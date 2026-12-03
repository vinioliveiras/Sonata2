/*
 * The window animations' curves and shapes (src/sonata-motion.hpp), with no
 * compositor: meson test -C build motion, or plain
 *   c++ -std=c++17 -I wayfire-plugin/src wayfire-plugin/tests/motion-test.cpp
 * (rust/crates/sonata-backend/tests/plugin_motion.rs runs it with the
 * workspace's tests). Each test is named after what went wrong.
 */
#include "sonata-motion.hpp"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

using namespace sonata_motion;

static int failures = 0;

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            std::printf("  %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++; \
        } \
    } while (0)

static bool near(double a, double b, double eps = 0.5)
{
    return std::abs(a - b) <= eps;
}

static const rect_t WIN{300, 120, 1000, 700};
static const rect_t SLOT{1500, 1010, 60, 50};          // a Dock tile, bottom right of the window
static const edge_t EDGES[] = {edge_t::bottom, edge_t::top, edge_t::left, edge_t::right};

/** Where the picture's point (px, py) (0..1, y down) sits on the screen in
 * rectangle r. */
static point_t in_rect(rect_t r, point_t pic)
{
    return {r.x + pic.x * r.w, r.y + pic.y * r.h};
}

/// Vini: the genie was gone before the eye could follow it (269 ms, Wayfire's
/// squeezimize timing); macOS's takes about half a second.
static void test_genie_too_quick_to_follow()
{
    CHECK(GENIE_MS >= 450 && GENIE_MS <= 650);
}

/// Vini: Sonata's genie didn't look like macOS's (WacOS's): the window slid
/// down uncompressed and was cut off at the Dock. Now every point starts on
/// the window, ends inside the slot (squeezed to it), whatever edge the
/// Dock is on -- and the picture's point is the right one.
static void test_genie_cut_the_window_off_instead_of_squeezing_it()
{
    for (edge_t e : EDGES)
    {
        for (double u : {0.0, 0.3, 1.0})
        {
            for (double v : {0.0, 0.5, 1.0})
            {
                point_t pic = picture_point(u, v, e);
                point_t a = genie_point(WIN, SLOT, e, u, v, 0), b = genie_point(WIN, SLOT, e, u, v, 1);
                point_t wa = in_rect(WIN, pic), sb = in_rect(SLOT, pic);
                CHECK(near(a.x, wa.x) && near(a.y, wa.y));
                CHECK(near(b.x, sb.x) && near(b.y, sb.y));
            }
        }
    }

    CHECK(near(genie_alpha(0), 1, 1e-9));
    CHECK(near(genie_alpha(1), 0, 1e-9));
    CHECK(near(genie_alpha(GENIE_FADE_FROM), 1, 1e-9));
}

/// The genie pours in bottom first (the edge nearest the Dock leads, the
/// far edge follows), and the window's lower part has narrowed toward the
/// slot before the top has moved much.
static void test_genie_moved_the_window_in_one_piece()
{
    const double p = 0.3;
    double near_edge = genie_row_travel(1, p), far_edge = genie_row_travel(0, p);
    CHECK(near_edge > far_edge + 0.1);
    CHECK(far_edge < 0.05);
    // the bottom row's width at the end of the funnel stage: well narrowed
    point_t l = genie_point(WIN, SLOT, edge_t::bottom, 0, 1, GENIE_FUNNEL);
    point_t r = genie_point(WIN, SLOT, edge_t::bottom, 1, 1, GENIE_FUNNEL);
    CHECK(r.x - l.x < WIN.w * 0.5);
    // ... and the top row still close to the window's width
    point_t tl = genie_point(WIN, SLOT, edge_t::bottom, 0, 0, GENIE_FUNNEL);
    point_t tr = genie_point(WIN, SLOT, edge_t::bottom, 1, 0, GENIE_FUNNEL);
    CHECK(tr.x - tl.x > WIN.w * 0.7);
    // rows never cross on the way (no fold in the picture)
    for (double q = 0; q <= 1.0001; q += 0.05)
    {
        double last = -1e9;
        for (int j = 0; j <= 40; j++)
        {
            double y = genie_point(WIN, SLOT, edge_t::bottom, 0.5, j / 40.0, q).y;
            CHECK(y >= last - 1e-6);
            last = y;
        }
    }
}

/// Restoring left the Dock as slowly as minimizing arrives in it; it now
/// leaves at speed and lands softly on the window, and ends exactly there.
static void test_genie_restore_crept_out_of_the_dock()
{
    // linear time: minimizing 0 -> 1, restoring 1 -> 0
    CHECK(near(genie_progress(0, false), 0, 1e-9) && near(genie_progress(1, false), 1, 1e-9));
    CHECK(near(genie_progress(1, true), 1, 1e-9) && near(genie_progress(0, true), 0, 1e-9));
    const double h = 0.02;
    double leaving_dock = (genie_progress(1, true) - genie_progress(1 - h, true)) / h;
    double arriving_dock = (genie_progress(1, false) - genie_progress(1 - h, false)) / h;
    CHECK(leaving_dock > 3 * arriving_dock);
}

/// macOS's timing curve, as CSS's "ease" (the same numbers).
static void test_genie_curve_was_not_macs()
{
    CHECK(near(mac_ease(0.5), 0.8024, 1e-3));
    CHECK(near(mac_ease(0.25), 0.4094, 1e-3));
    double last = 0;
    for (double t = 0; t <= 1.0001; t += 0.01)
    {
        double y = mac_ease(t);
        CHECK(y >= last - 1e-9 && y <= 1 + 1e-9);
        last = y;
    }
}

/// Vini: opening windows wobbled (92% to 102% over 360 ms) next to the
/// light settle he liked (WacOS, macOS): a small grow, a hair past the size
/// and back, done in about a quarter of a second.
static void test_windows_opened_with_a_wobble()
{
    CHECK(POP_MS >= 180 && POP_MS <= 300);
    CHECK(near(pop_scale(0), POP_FROM, 1e-9) && POP_FROM >= 0.95);
    CHECK(near(pop_scale(1), 1, 1e-9));
    double top = 0, low = 2;
    for (double t = 0; t <= 1.0001; t += 0.005)
    {
        top = std::max(top, pop_scale(t));
        low = std::min(low, pop_scale(t));
    }

    CHECK(top > 1.0005 && top < 1.005);      // a settle, not a bounce
    CHECK(low >= POP_FROM - 1e-9);
    CHECK(near(pop_scale(0.98), 1, 2e-3));   // nothing left to jump at the end
    CHECK(near(pop_alpha(0), 0, 1e-9) && near(pop_alpha(POP_FADE_PART), 1, 1e-9));
}

/// Closing: quick at first, small, and gone in time.
static void test_windows_closed_slowly()
{
    CHECK(near(close_alpha(0), 1, 1e-9) && near(close_scale(0), 1, 1e-9));
    CHECK(near(close_alpha(CLOSE_PART), 0, 1e-9) && near(close_scale(CLOSE_PART), CLOSE_TO, 1e-9));
    CHECK(close_alpha(CLOSE_PART / 4) < 0.6);
    CHECK(POP_MS * CLOSE_PART <= 220);
}

/// Zoom's frame overshot its place by up to 10 px and came back; it lands
/// softly now, never past it.
static void test_zoom_overshot_its_place()
{
    for (auto [a, b] : std::vector<std::pair<double, double>>{{100, 1100}, {1100, 100}, {0, 5}})
    {
        double last = a;
        for (double t = 0; t <= 1.0001; t += 0.01)
        {
            double x = zoom_lerp(a, b, t);
            CHECK((b > a) ? (x >= last - 1e-9 && x <= b + 1e-9) : (x <= last + 1e-9 && x >= b - 1e-9));
            last = x;
        }

        CHECK(near(zoom_lerp(a, b, 1), b, 1e-9));
        CHECK(std::abs(zoom_lerp(a, b, 0.5) - a) > 0.8 * std::abs(b - a));   // quick at first
    }

    CHECK(ZOOM_MS >= 200 && ZOOM_MS <= 300);
}

/// The Dock's edge from its tile's centre, on a 1920 x 1080 output.
static void test_dock_edge_from_its_tile()
{
    CHECK(dock_edge(960, 1060, 1920, 1080) == edge_t::bottom);
    CHECK(dock_edge(960, 20, 1920, 1080) == edge_t::top);
    CHECK(dock_edge(20, 540, 1920, 1080) == edge_t::left);
    CHECK(dock_edge(1900, 540, 1920, 1080) == edge_t::right);
}

int main()
{
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"test_genie_too_quick_to_follow", test_genie_too_quick_to_follow},
        {"test_genie_cut_the_window_off_instead_of_squeezing_it", test_genie_cut_the_window_off_instead_of_squeezing_it},
        {"test_genie_moved_the_window_in_one_piece", test_genie_moved_the_window_in_one_piece},
        {"test_genie_restore_crept_out_of_the_dock", test_genie_restore_crept_out_of_the_dock},
        {"test_genie_curve_was_not_macs", test_genie_curve_was_not_macs},
        {"test_windows_opened_with_a_wobble", test_windows_opened_with_a_wobble},
        {"test_windows_closed_slowly", test_windows_closed_slowly},
        {"test_zoom_overshot_its_place", test_zoom_overshot_its_place},
        {"test_dock_edge_from_its_tile", test_dock_edge_from_its_tile},
    };
    for (auto& [name, run] : tests)
    {
        int before = failures;
        run();
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", name.c_str());
    }

    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
