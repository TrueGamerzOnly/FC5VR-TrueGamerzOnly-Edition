#pragma once
// carstow (personal build v49, user 26 Dec 2026: "i also dont know how to put the gun back when i have it out in a vehicle"): with the driver's sidearm out, the grip let go
// at the hip puts it away, as on foot; so does a quick tap of the grip anywhere. Taking the wheel or bars still does. (PC test: carstowtest.cpp.)
namespace fc5::carstow
{
    struct Stow
    {
        static constexpr double kTap = 0.35, kDrawn = 1.0;   // s: a tap; a press that drew the gun counts at the hip only after this long
        bool   was{ false }, out_at_press{ false };
        double press_t{ -100.0 };
        // Each pad poll. on: driving with the layout that draws it. True once: put it away.
        bool step(double t, bool on, bool grip, bool gun_out, bool at_hip)
        {
            if (!on) {
                was          = grip;
                out_at_press = false;
                press_t      = t;
                return false;
            }
            if (grip && !was) {
                press_t      = t;
                out_at_press = gun_out;
            }
            const bool let_go = was && !grip;
            was               = grip;
            if (!let_go || !gun_out) return false;
            const double held = t - press_t;
            return (out_at_press && held < kTap) || (at_hip && (out_at_press || held > kDrawn));
        }
    };
}
