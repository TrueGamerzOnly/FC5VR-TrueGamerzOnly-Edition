// handacts, second part (FarCry5HandActs2.h): the switches, the game's prompts, the torch's ray, the logs.
#include "FarCry5HandActs2.h"
#include "FarCry5Heavy.h"
#include "FarCry5Lua.h"
#include "FarCry5RopeHand.h"
#include "FarCry5ZipHand.h"
#include "FarCry5Bandage.h"

#include <imgui.h>
#include <spdlog/spdlog.h>
#include <windows.h>

#include <atomic>
#include <chrono>
#include <mutex>

namespace fc5::heavy
{
    namespace
    {
        std::atomic<bool>     g_on{ true }, g_early{ true }, g_melee{ false }, g_press{ false };
        std::atomic<int>      g_ms{ 800 };
        std::atomic<uint64_t> g_held_ms{ 0 }, g_press_ms{ 0 };
    }
    void  note_held(bool melee) { g_melee = melee; g_held_ms = GetTickCount64(); }
    bool  held() { return g_melee.load() && GetTickCount64() - g_held_ms.load() < 200; }
    bool  on() { return g_on.load(); }
    bool  early() { return g_early.load(); }
    float hold_s() { return 0.001f * float(g_ms.load()); }
    void  set_press(bool press) { if (press) g_press_ms = GetTickCount64(); g_press = press; }
    bool  press() { return g_press.load() && GetTickCount64() - g_press_ms.load() < 200; }   // (never stuck down if the pad's part stops running)
    bool  busy() { const uint64_t t = g_press_ms.load(); return t != 0 && GetTickCount64() - t < 400; }
}

namespace fc5::cheats
{
    namespace { std::atomic<bool> g_god{ false }, g_full{ false }; }
    bool god() { return g_god.load(); }
    bool no_reload() { return g_full.load(); }
    void draw_menu(std::string& cmds, const std::function<void(const char*)>& hint)
    {
        bool g = g_god.load(), f = g_full.load();
        if (ImGui::Checkbox("God mode##godmode", &g)) cmds += g ? "godmode on\n" : "godmode off\n";
        hint("Nothing hurts you. The game's own god mode. Stays as you set it until you change it.");
        if (ImGui::Checkbox("Never reload, ammo not used##noreload", &f)) cmds += f ? "noreload on\n" : "noreload off\n";
        hint("The gun in your hand stays full and your spare ammo stays as it is. Reloading by hand rests while this is on and comes back when you turn it off.");
    }
}

namespace fc5::acts2
{
    namespace
    {
        struct Switch { const char* cmd; const char* label; const char* text; std::atomic<bool> v{ true }; };
        Switch g_sw[kActs]{
            { "grabhands", "Grab things to use them", "When the game shows its use prompt, reach out with the free hand and grip: search a body, pick something up, open a door, get in a vehicle, work on a lock or an alarm. Keep the grip closed until it is done. Left Y still works." },
            { "dragbodies", "Carry bodies", "Over a body with the right stick's prompt up, reach down (or crouch) and grip to lift it. Open the hand to put it down. The stick click still works." },
            { "takehands", "Takedowns by grabbing", "Behind an enemy, with the takedown prompt up, grip ahead of you. In the takedown, when the game shows the buttons: flick a hand forward for a throwing knife, grip at the hip for the pistol, where your grenades are for a grenade." },
            { "revivehands", "Revive with your hands", "Beside someone who is down, with the prompt up, put both hands together and push down again and again." },
            { "binochands", "Binoculars by raising your hands", "Raise both hands to your eyes as if you held binoculars. Lower them to put the binoculars away." },
            { "pointhands", "Point and wave for companions", "Point with your index finger (grip closed, finger off the trigger): a laser shows the spot. Hold it still for a moment and the first companion goes there (the laser turns green). Keep pointing and the second one goes too. Wave a raised open hand to call them back." },
            { "maphands", "Open the map like a map", "With empty hands close both fists together in front of you and pull them apart. The menu button still opens and closes it." },
            { "hornhands", "Horn in the middle of the wheel", "Push your hand on the middle of the steering wheel." },
            { "doorhands", "Get out by the door", "In a vehicle, grip beside you with the left hand and push outwards." },
            { "torchhands", "Repair torch burns by itself", "Hold the repair torch close to what you repair and it burns, no trigger needed." },
            { "scopebreath", "Hold your breath at the scope", "With both hands on the gun and the sight at your eye (scope, red dot or iron sights, pistols too) the aim gets steadier for about seven seconds. A tick tells when it starts and when it is over." },
        };
        std::atomic<int>      g_said{ 0 };
        std::atomic<bool>     g_pointing{ false }, g_point_other{ true }, g_point_finger{ true }, g_wheel_hand{ true };
        std::atomic<int>      g_point_sent{ 0 };
        std::atomic<float>    g_breath{ 0.0f }, g_binoc{ 1.0f };
        std::atomic<int>      g_breath_news{ 0 };
        std::mutex            g_mx;
        bool                  g_torch = false;
        V3                    g_torch_dir{};
        float                 g_along = 9.0f;
        uint64_t              g_entity = 0, g_ray_ms = 0;
        double now_s() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    }

    bool on(int a) { return g_sw[a].v.load(); }
    bool say() { return g_said.fetch_add(1) < 900; }
    std::string states()
    {
        std::string s;
        for (int i = 0; i < 128; ++i) if (fc5::lua::player_state(i)) s += " " + std::to_string(i);
        return s.empty() ? " none" : s;
    }
    bool prompt(int pad)
    {
        const uint64_t t = fc5::padglyph::pad_prompt_ms(pad);
        return t != 0 && GetTickCount64() - t <= 300;
    }
    void prompt_log()
    {
        static std::mutex mx;
        static uint32_t   was = 0;
        static int        lines = 0;
        static uint64_t   next = 0;
        std::unique_lock  lk{ mx, std::try_to_lock };
        const uint64_t    now = GetTickCount64();
        if (!lk.owns_lock() || now < next || lines >= 2500) return;
        next = now + 100;
        uint32_t m = 0;
        for (int p = 0; p < fc5::padglyph::pad_count() && p < 32; ++p) if (prompt(p)) m |= 1u << p;
        if (m == was) return;
        was = m;
        ++lines;
        std::string s;
        for (int p = 0; p < 32; ++p) if (m >> p & 1) s += std::string{ " " } + fc5::padglyph::pad_name(p);
        spdlog::warn("[Prompt] the game shows:{}; states{}", s.empty() ? " nothing" : s, states());   // (a warning: kept with sessionlogs off)
    }
    void set_pointing(bool v, bool other, int sent) { g_point_other = other; g_point_sent = sent; g_pointing = v; }
    int  point_sent() { return g_point_sent.load(); }
    bool point_other() { return g_point_other.load(); }
    bool point_finger() { return g_point_finger.load(); }
    bool wheel_hand_on() { return g_wheel_hand.load(); }
    PointRay& point_ray() { static PointRay r; return r; }
    bool pointing() { return g_pointing.load(); }
    void set_torch(bool out, const V3& dir) { std::lock_guard _{ g_mx }; g_torch = out; g_torch_dir = dir; }
    bool torch_dir(V3& dir) { std::lock_guard _{ g_mx }; dir = g_torch_dir; return g_torch; }
    void note_torch(bool any, float along, uint64_t entity) { std::lock_guard _{ g_mx }; g_along = any ? along : 9.0f; g_entity = any ? entity : 0; g_ray_ms = GetTickCount64(); }
    float torch_along(uint64_t& entity) { std::lock_guard _{ g_mx }; entity = g_entity; return GetTickCount64() - g_ray_ms < 250 ? g_along : 9.0f; }
    float breath_step(bool close)
    {
        static Breath b;
        static bool   was = false;
        const float   v = b.step(now_s(), close && on(kBreath));
        const bool    full = v > 0.5f;
        if (full != was && say()) spdlog::warn("[Acts2] scopebreath: {} ({:.1f} s of breath left)", full ? "held" : "let out", b.air);
        if (full != was) g_breath_news = full ? 1 : 2;
        was      = full;
        g_breath = v;
        return v;
    }
    float breath() { return g_breath.load(); }
    int   breath_news() { return g_breath_news.exchange(0); }
    void  note_binoc(float mag) { g_binoc = mag; }
    float binoc() { return g_binoc.load(); }
    // On the cable: 95 or 15 with 20 while getting on, 19 with 20 in the ride; 15 20 91 is letting go (the user's logs of 27 Dec).
    bool zip_now()
    {
        using fc5::lua::player_state;
        return player_state(95) || (player_state(20) && (player_state(19) || (player_state(15) && !player_state(91))));
    }
    bool carry_now()
    {
        static std::atomic<uint64_t> last{ 0 };
        const uint64_t now = GetTickCount64();
        if (fc5::lua::player_state(77) || fc5::lua::player_state(78)) { last = now; return true; }
        return last.load() != 0 && now - last.load() < (fc5::lua::player_state(15) ? 2500u : 400u);   // (putting it down: 0.9 s of animation in the log)
    }
    bool scripted_now() { return fc5::lua::player_state(15); }
    bool zip_hand(int frame, int side, glm::mat3& rot, glm::vec3& pos, const char* how)
    {
        static std::mutex mx;
        static float      u = 0.0f;
        static int        pair = -1, lines = 0;
        static double     was = 0.0, next = 0.0;
        const bool ride = fc5::acts::zip_on() && zip_now();
        std::lock_guard _{ mx };
        if (!ride && u <= 0.0f) return false;
        const double now = now_s();
        if (ride) fc5::lua::zip_near(pos.x, pos.y, pos.z);
        if ((frame >> 1) != pair) {   // once for both eyes
            const float dt = float(std::clamp(now - was, 0.0, 0.1));
            pair = frame >> 1;
            was  = now;
            u    = std::clamp(u + (ride ? dt : -dt) / fc5::ziphand::kSecs, 0.0f, 1.0f);
        }
        static fc5::ziphand::Cable c;
        float p[fc5::ziphand::kPts][3];
        c.n = fc5::lua::zip_line(p, fc5::ziphand::kPts);
        for (int i = 0; i < c.n; ++i) c.p[i] = { p[i][0], p[i][1], p[i][2] };
        const glm::vec3 from = pos;
        const auto      f    = fc5::ropehand::usual_fist(side);
        const float     d    = c.n > 1 ? fc5::ziphand::snap(c, u, f.c, f.axis, rot, pos) : 1e9f;
        if (now > next && lines < 200) {
            next = now + 0.5;
            ++lines;
            if (c.n > 1) spdlog::warn("[Zip] the {} hand ({}): the cable {:.2f} m from it ({:+.2f} m higher after the move), {:.0f}% on it, the fist {}; states{}", side ? "left" : "right", how, d, pos.z - from.z, 100.0f * u, f.ok ? "as drawn" : "the usual", states());
            else spdlog::warn("[Zip] the {} hand ({}): no cable read; states{}", side ? "left" : "right", how, states());
        }
        return c.n > 1 && pos != from;
    }

    void zip_log(bool riding)
    {
        static bool     was = false;
        static uint64_t next = 0;
        static int      lines = 0;
        if (riding != was) { was = riding; if (lines < 200) fc5::lua::body_bones(riding); }
        const uint64_t now = GetTickCount64();
        if (!riding || now < next || lines >= 200) return;
        next = now + 250;
        float       p[64][3]{};
        const char* n[64]{};
        int64_t     age = -1;
        const int   c = fc5::lua::body_bones_read(p, n, 64, age);
        if (c <= 0 || age > 400) return;
        ++lines;
        std::string s;
        for (int i = 0; i < c; ++i)
            for (const char* w : { "Head", "Camera", "Hips", "LeftHand", "RightHand", "IK_LeftHand", "IK_RightHand" })
                if (std::string{ w } == n[i]) s += fmt::format(" {} ({:.2f} {:.2f} {:.2f})", w, p[i][0], p[i][1], p[i][2]);
        spdlog::warn("[Acts2] zipline body:{}", s);
    }

    bool command(const std::string& cmd, const std::string& arg, bool& persist)
    {
        if (cmd == "heavyhands" || cmd == "heavyearly") {
            (cmd == "heavyhands" ? heavy::g_on : heavy::g_early) = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist = true;
            return true;
        }
        if (cmd == "godmode" || cmd == "noreload") {
            const bool v = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            (cmd == "godmode" ? cheats::g_god : cheats::g_full) = v;
            spdlog::warn("[Cheats] {} {}", cmd, v ? "on" : "off");
            persist = true;
            return true;
        }
        if (cmd == "wheelhand") { g_wheel_hand = arg.empty() || arg == "on" || arg == "1" || arg == "true"; persist = true; return true; }
        if (cmd == "pointfinger") { g_point_finger = arg.empty() || arg == "on" || arg == "1" || arg == "true"; persist = true; return true; }
        if (cmd == "meleethrowbutton") { heavy::g_throw_need = arg.empty() || arg == "on" || arg == "1" || arg == "true"; persist = true; return true; }
        if (cmd == "bandage") { fc5::bandage::set_on(arg.empty() || arg == "on" || arg == "1" || arg == "true"); persist = true; return true; }
        if (cmd == "bandagesize") { fc5::bandage::set_size(arg.empty() ? 1.0f : float(std::atof(arg.c_str()))); persist = true; return true; }
        if (cmd == "heavyms") { heavy::g_ms = std::clamp(std::atoi(arg.c_str()), 200, 3000); persist = true; return true; }
        for (auto& s : g_sw) {
            if (cmd != s.cmd) continue;
            s.v     = arg.empty() || arg == "on" || arg == "1" || arg == "true";
            persist = true;
            return true;
        }
        return false;
    }
    void draw_menu(std::string& cmds, const std::function<void(const char*)>& hint)
    {
        for (auto& s : g_sw) {
            bool v = s.v.load();
            if (ImGui::Checkbox((std::string{ s.label } + "##" + s.cmd).c_str(), &v)) cmds += std::string{ s.cmd } + (v ? " on\n" : " off\n");
            hint(s.text);
        }
        bool pf = g_point_finger.load();
        if (ImGui::Checkbox("Companions go where your finger points##pointfinger", &pf)) cmds += pf ? "pointfinger on\n" : "pointfinger off\n";
        hint("On: the laser comes from your hand. Off: the companion goes where you look, and the laser ends there.");
        bool wh = g_wheel_hand.load();
        if (ImGui::Checkbox("Weapon wheel: pick by moving your left hand##wheelhand", &wh)) cmds += wh ? "wheelhand on\n" : "wheelhand off\n";
        hint("Hold the wheel open and move your left hand toward the weapon you want, then let go of the button. The right stick still works.");
        bool bn = fc5::bandage::on();
        if (ImGui::Checkbox("Show the bandage##bandage", &bn)) cmds += bn ? "bandage on\n" : "bandage off\n";
        hint("Wrapping your arm to heal: a roll of gauze in your hand, the bandage on your arm as far as you have wrapped it. It stays on for half a minute.");
        int bs = int(std::lround(100.0f * fc5::bandage::size()));
        if (ImGui::SliderInt("How wide round the arm##bandagesize", &bs, 70, 200, "%d %%")) { fc5::bandage::set_size(0.01f * float(bs)); cmds += fmt::format("bandagesize {:.2f}\n", 0.01f * float(bs)); }
        hint("Larger if the bandage is hidden under your sleeve, smaller if it floats around the arm.");
        bool hv = heavy::g_on.load(), he = heavy::g_early.load();
        int  ms = heavy::g_ms.load();
        if (ImGui::Checkbox("Heavy attack by winding up##heavyhands", &hv)) cmds += hv ? "heavyhands on\n" : "heavyhands off\n";
        hint("With a melee weapon: draw it back over your shoulder until it buzzes, then swing hard. For heavy enemies and walls that break. Holding the trigger still works.");
        if (ImGui::Checkbox("Heavy attack: hold from the buzz, let go in the swing##heavyearly", &he)) cmds += he ? "heavyearly on\n" : "heavyearly off\n";
        hint("The game strikes when the button is let go, so with this on the blow lands with your swing. Lower the weapon to call it off. Off: the button is only pressed once you swing and the blow comes about a second later.");
        if (ImGui::SliderInt("Heavy attack: button held##heavyms", &ms, 200, 3000, "%d ms")) { heavy::g_ms = ms; cmds += fmt::format("heavyms {}\n", ms); }
        hint("Only with the switch above off: how long the attack button is held once you swing.");
        bool tb = heavy::g_throw_need.load();
        if (ImGui::Checkbox("Throw melee weapons only with the other trigger held##meleethrowbutton", &tb)) cmds += tb ? "meleethrowbutton on\n" : "meleethrowbutton off\n";
        hint("Hold your other hand's trigger, swing and let go of the weapon to throw it. Without the trigger the same swing is a heavy attack. Off: any swing you let go of throws.");
    }
}
