#include "ModConfig.h"
#include "Mods.hpp"
#include <mods/VR.hpp>
#include <mods/VRConfig.hpp>
#ifdef _DEBUG
#include <nvidia/ShaderDebugOverlay.h>
#endif

#include "ModSettings.h"
#include "FarCry5/FarCry5Stereo.h"
#include "FarCry5/FarCry5Gesture.h"
#include "FarCry5/FarCry5Probe.h"
#include "FarCry5/FarCry5Lua.h"
#include "FarCry5/FarCry5LoadPopup.h"
#include "FarCry5/FarCry5FirstGun.h"
#include "FarCry5/FarCry5Reload.h"
#include "FarCry5/FarCry5SteerTune.h"
#include "FarCry5/FarCry5DsHold.h"
#include "FarCry5/FarCry5BulletSpeed.h"
#include "FarCry5/FarCry5FootPad.h"
#include "FarCry5/FarCry5RoomScale.h"
#include "FarCry5/FarCry5Grapple.h"
#include "FarCry5/FarCry5HookThrow.h"
#include "FarCry5/FarCry5Ladder.h"
#include "FarCry5/FarCry5RopeHand.h"
#include "FarCry5/FarCry5ShotAim.h"
#include "FarCry5/FarCry5Suit.h"
#include "FarCry5/FarCry5Vault.h"
#include "FarCry5/FarCry5CarStow.h"
#include "FarCry5/FarCry5HandActs.h"
#include "FarCry5/FarCry5HandActs2.h"
#include "FarCry5/FarCry5Bandage.h"
#include "FarCry5/FarCry5Heavy.h"
#include "FarCry5/FarCry5BodyIk.h"
#include "FarCry5/FarCry5ThrowTarget.h"
#include <mutex>

namespace ModSettings {
    // HudScale g_hudScale;
    // CrosshairTranslate g_crosshairTranslate;
    // AW2InternalSettings g_aw2_settings;
    // AW2GameFlow g_game_state;
    // DebugAndCalibration g_debugAndCalibration;
}

Mods::Mods() {
    m_mods.emplace_back(VRConfig::get());
    // Before VR: its on_present prepares the AFW held eye that VR's submission then uses.
    m_mods.emplace_back(FarCry5Stereo::Get());
    m_mods.emplace_back(VR::get());
#ifdef _DEBUG
    m_mods.emplace_back(ShaderDebugOverlay::Get());
#endif
}




// The game's pad rumble on the controllers. A pad has a heavy left motor and a light right one, and the game puts its
// shots mostly on the heavy one: the framework's motor-by-side routing (rumble game) buzzed only the left hand when firing
// (tester, author 24 Oct). FarCry5Stereo::rumble_hands decides which hand gets what (rumble gun|both|game, rumblegain).
void VR::on_xinput_set_state(uint32_t* retval, uint32_t user_index, XINPUT_VIBRATION* vibration) {
    if (user_index != m_lowest_xinput_user_index || vibration == nullptr) {
        return;
    }
    if (!is_using_controllers()) {
        return;
    }
    float amp[2]{};   // the left controller, the right controller
    FarCry5Stereo::Get()->rumble_hands(vibration->wLeftMotorSpeed / 65535.0f, vibration->wRightMotorSpeed / 65535.0f, amp);
    if (amp[0] > 0.0f) trigger_haptic_vibration(0.0f, 0.1f, 1.0f, amp[0], get_left_joystick());
    if (amp[1] > 0.0f) trigger_haptic_vibration(0.0f, 0.1f, 1.0f, amp[1], get_right_joystick());
}

// drivegunthrottle (FarCry5Drive.cpp, patch 15): when the pad last sent Y or LB while driving (the mod's driveready tap, the right trigger's
// shot or the player's own), and when the game last put the sidearm away: right A sends no RT around them.
static std::atomic<int64_t> s_drive_draw_ms{ -100000 }, s_drive_gun_off_ms{ -100000 };
static std::atomic<bool>    s_drive_gun_was{ false };
// drivereadykeep (FarCry5Drive.h): a right grip away from the wheel drew the sidearm and it is kept out (drawn again whenever the game puts it away).
static std::atomic<bool>    s_drive_keep{ false };

void VR::on_xinput_get_state(uint32_t* retval, uint32_t user_index, XINPUT_STATE* state) {
//    ZoneScopedN(__FUNCTION__);
    // The hooked XInputGetState hands over a whole XINPUT_STATE: the pad is after the packet number
    // (the Starfield code this comes from passed the pad itself; cast here, every write landed 4 bytes
    // early: stick X on the buttons, stick Y on the triggers).
    auto pXinputGamepad = &state->Gamepad;
    // The game only polls XInput while some pad is plugged in, so the mod plugs in a virtual one
    // (ViGEm); the state the game reads is still built here, in the hook: the controllers replace
    // whatever the polled pad reports and every other pad is hidden.
    const bool from_pad = FarCry5Stereo::Get()->in_pad_update();
    const uint32_t probe_ret_in = *retval;
    struct ProbeOnExit
    {
        uint32_t* r; uint32_t in; uint32_t idx; XINPUT_GAMEPAD* g;
        ~ProbeOnExit() { fc5::probe::note_xinput(FarCry5Stereo::Get()->in_pad_update(), false, idx, in, *r, g); }
    } probe_on_exit{ retval, probe_ret_in, user_index, pXinputGamepad };

    const auto now = std::chrono::steady_clock::now();

    if (!from_pad) {
    if (now - m_last_xinput_update > std::chrono::seconds(2)) {
        m_lowest_xinput_user_index = user_index;
    }

    if (user_index < m_lowest_xinput_user_index) {
        m_lowest_xinput_user_index = user_index;
        spdlog::info("[VR] Changed lowest XInput user index to {}", user_index);
    }

    if (user_index != m_lowest_xinput_user_index) {
        if (!m_spoofed_gamepad_connection && is_using_controllers()) {
            spdlog::info("[VR] XInputGetState called, but user index is {}", user_index);
        }
        if (is_using_controllers()) {
            // Only the pad the VR controllers drive exists for the game (a headset runtime's own
            // gamepad emulation would add its own buttons and sticks).
            *retval = ERROR_DEVICE_NOT_CONNECTED;
            std::memset(state, 0, sizeof(*state));
        }
        return;
    }

    if (!m_spoofed_gamepad_connection) {
        spdlog::info("[VR] Successfully spoofed gamepad connection @ {}", user_index);
    }

    m_last_xinput_update = now;
    m_spoofed_gamepad_connection = true;
    }

    if (is_using_controllers_within(std::chrono::minutes(5)))
        if (is_using_controllers_within(std::chrono::minutes(5)))
        {
            *retval = ERROR_SUCCESS;

        }

    // Tests (gesturegrip, throwtest): the simulated hands count as controller use (the simulator's controllers send no input).
    if (fc5::gesture::test_input()) m_last_controller_update = now;
    // padsim (test command): grips and sticks of the physical left / right controller replaced.
    const auto pad_sim = FarCry5Stereo::Get()->pad_sim();
    if (pad_sim.on) m_last_controller_update = now;
    // roomscale: a push on its way counts as controller use too (a player walking in the room may touch nothing for a while).
    if (fc5::roomscale::pushing()) m_last_controller_update = now;
    const auto axis_of = [&](vr::VRInputValueHandle_t h) {
        if (!pad_sim.on) return get_joystick_axis(h);
        const float* a = h == m_left_joystick ? pad_sim.l : pad_sim.r;
        return Vector2f{ a[0], a[1] };
    };
    const auto grip_of = [&](vr::VRInputValueHandle_t h) {
        if (!pad_sim.on) return is_action_active(m_action_grip, h);
        return h == m_left_joystick ? pad_sim.lgrip : pad_sim.rgrip;
    };
    if (!is_using_controllers()) {
        VR::s_fc5_menu_trigger = false;
        return;
    }
    // The VR controllers are the whole pad: whatever a physical or emulated pad in this slot reports
    // is dropped (the packet number must still change for the game to take the new state).
    {
        static DWORD packet = 0;
        std::memset(pXinputGamepad, 0, sizeof(*pXinputGamepad));
        state->dwPacketNumber = ++packet;
    }

//    // Clear button state for VR controllers
//    if (is_using_controllers_within(std::chrono::seconds(5))) {
//        state->Gamepad.wButtons = 0;
//        state->Gamepad.bLeftTrigger = 0;
//        state->Gamepad.bRightTrigger = 0;
//        state->Gamepad.sThumbLX = 0;
//        state->Gamepad.sThumbLY = 0;
//        state->Gamepad.sThumbRX = 0;
//        state->Gamepad.sThumbRY = 0;
//    }


    const auto wants_swap = m_swap_controllers->value();
    const auto left_joystick = !wants_swap ? get_left_joystick():get_right_joystick();
    const auto right_joystick = !wants_swap? get_right_joystick():get_left_joystick();

    const auto& a_button_left = !wants_swap ? m_action_a_button_left : m_action_a_button_right;
    const auto& a_button_right = !wants_swap ? m_action_a_button_right : m_action_a_button_left;

    const auto is_right_a_button_down = is_action_active_any_joystick(a_button_right);
    const auto is_left_a_button_down = is_action_active_any_joystick(a_button_left);

    const auto is_left_joystick_click_down = is_action_active(m_action_joystick_click, left_joystick);
    const auto is_right_joystick_click_down = is_action_active(m_action_joystick_click, right_joystick);

    static bool ui_toggle_active = false;
    bool both_clicks_down = is_left_joystick_click_down && is_right_joystick_click_down;

    if (both_clicks_down && !ui_toggle_active && !Framework::s_fc5_test_mode.load()) {
        ui_toggle_active = true;
        g_framework->set_draw_ui(!g_framework->is_drawing_ui());
    } else if (!is_left_joystick_click_down || !is_right_joystick_click_down) {
        ui_toggle_active = false;
    }

    if (g_framework->is_drawing_ui()) {
        // The F11 menu: right stick scrolls / nudges sliders, the right trigger clicks.
        const auto axis = axis_of(right_joystick);
        const bool trigger = is_action_active(m_action_trigger, right_joystick);
        FarCry5Stereo::Get()->set_menu_input(axis.x, axis.y, trigger);
        VR::s_fc5_menu_trigger = trigger;   // clicks through OverlayComponent, with A
        return;
    }
    FarCry5Stereo::Get()->set_menu_input(0.0f, 0.0f, false);
    VR::s_fc5_menu_trigger = false;
    if (FarCry5Stereo::Get()->ofxr_menu_open()) {
        // ofxrmenu (FarCry5Stereo.h): OFXR Bridge's own menu is open: the pad stays all zero (as with the F11 menu open) and the controllers
        // drive that menu (right stick the pointer, right trigger the left button, left stick the arrow keys, right A Enter, right B Esc).
        const auto& b_right = !wants_swap ? m_action_b_button_right : m_action_b_button_left;
        const auto  r_axis  = axis_of(right_joystick);
        const auto  l_axis  = axis_of(left_joystick);
        FarCry5Stereo::Get()->ofxr_menu_pad(r_axis.x, r_axis.y, l_axis.x, l_axis.y, is_action_active(m_action_trigger, right_joystick), is_right_a_button_down,
                                            is_action_active_any_joystick(b_right));
        FarCry5Stereo::Get()->set_turn_input(0.0f);
        return;
    }
    // firstguntip (FarCry5FirstGun.cpp): while the weapon tips popup shows (the game paused), nothing of the player's reaches the game (the pad
    // stays all zero, as with the F11 menu open); right A or the right trigger closes it (a press that starts 2 s or more after it showed), and
    // that press is held back until let go (A is the jump, the trigger fires).
    if (fc5::firstgun::hold_input(is_right_a_button_down || is_action_active(m_action_trigger, right_joystick))) return;
    // loadpopup (FarCry5LoadPopup.cpp): while "VR mod loading" shows, the player's grips, triggers, buttons and sticks do not reach the game;
    // the mod's own presses (the look at the sidearm slot) and the camera's steering onto the head still do.
    const bool load_block = fc5::loadpopup::blocking();
    // drivebuttons (FarCry5Drive.cpp; author 5 Nov 22:47): driving a car, quad, motorcycle or boat (vehscript type 0, 1, 3), right A
    // is the throttle (RT), left X brakes / reverses (LT) and a double left X is the handbrake (B); the triggers, grips and the right stick no
    // longer accelerate or brake there (below). driveplanestick off (author): in a plane
    // (type 5) the right stick sends nothing.
    // Patch 15 v2 (author 7 Nov 20:41): only the driver's seat (or the seat not known yet) gets the
    // A throttle. Riding (vehscript's driver 0: a passenger or a gun seat), the game's RT shoots, so right A is pad A there (change seat) as on
    // foot (pad A: jump), in the air and with drivebuttons off; pad A never fires a weapon.
    int veh_type_now = -1;
    int veh_drv_now  = -1;
    if (FarCry5Stereo::Get()->in_vehicle() && !FarCry5Stereo::Get()->flat_screen_on()) {
        int drv = -1, type = -1;
        if (fc5::lua::vehicle_state(drv, type) == 1) {
            veh_type_now = type;
            veh_drv_now  = drv;
        }
    }
    const bool btn_type    = fc5::drive::buttons() && (veh_type_now == 0 || veh_type_now == 1 || veh_type_now == 3);
    // Personal build: a prompt that waits for A while driving never got it (A is the throttle): the game was stuck (22:27:35 to the end). Paused by
    // the game: A and X are the pad's again (a press held from before waits until let go). Not paused, but A held 1.2 s with the vehicle standing
    // still: pad A as well, until let go.
    const bool veh_paused = btn_type && fc5::lua::pause_byte() > 0;
    const bool btn_layout = btn_type && veh_drv_now != 0 && !veh_paused;
    bool       prompt_a   = false, paused_a_wait = false;
    {
        static std::mutex mx;
        static bool       was = false, wait = false, sent = false;
        static std::chrono::steady_clock::time_point since{};
        static int        said = 0;
        std::lock_guard _{ mx };
        const auto t = std::chrono::steady_clock::now();
        if (veh_paused != was) {
            was  = veh_paused;
            wait = veh_paused && is_right_a_button_down;
            if (said++ < 40) spdlog::info("[Pad] driveprompt: the game {} while driving: right A is {}", veh_paused ? "paused" : "goes on", veh_paused ? "pad A" : "the throttle again");
        }
        if (!is_right_a_button_down) wait = false;
        paused_a_wait = wait;
        if (!btn_layout || load_block || !is_right_a_button_down || (!sent && FarCry5Stereo::Get()->veh_speed_now() > 0.3f)) {
            since = {};
            sent  = false;
        } else if (since == std::chrono::steady_clock::time_point{}) {
            since = t;
        } else if (t - since > std::chrono::milliseconds(1200)) {
            if (!sent && said++ < 40) spdlog::info("[Pad] driveprompt: right A held 1.2 s and the vehicle stands still: pad A sent too (a prompt may be waiting for it)");
            sent = true;
        }
        prompt_a = sent;
    }
    {
        static std::atomic<int> rd_said{ 0 };
        static std::atomic<bool> rd_was{ false };
        const bool riding = btn_type && veh_drv_now == 0;
        if (rd_was.exchange(riding) != riding && rd_said.fetch_add(1) < 20)
            spdlog::info(riding ? "[Drive] drivebuttons: riding (not the driver's seat): right A is pad A (change seat), never the throttle or RT"
                                : "[Drive] drivebuttons: no longer riding");
    }
    const auto btn         = fc5::drive::buttons_poll(btn_layout && !load_block, is_right_a_button_down, is_left_a_button_down, veh_type_now);
    const bool plane_quiet = veh_type_now == 5 && !fc5::drive::plane_stick();

    // footbuttons (FarCry5FootPad.h; author 11 Nov): on foot (no vehicle seat, not the flat
    // screen, no load) left X held is LB (the weapon wheel) instead of B, and the left trigger held is the D-pad modifier instead of LB (below).
    // A left X or left trigger held when this starts or ends sends nothing until let go (no wheel from a held brake, no throttle from a held modifier).
    const bool foot_now     = fc5::footpad::foot_buttons() && !load_block && !FarCry5Stereo::Get()->flat_screen_on() && !FarCry5Stereo::Get()->in_any_vehicle();
    const bool left_trig_in = !load_block && is_action_active(m_action_trigger, left_joystick);
    static std::atomic<bool> fb_was{ false }, fb_x_wait{ false }, fb_lt_wait{ false };
    if (fb_was.exchange(foot_now) != foot_now) {
        fb_x_wait  = is_left_a_button_down;
        fb_lt_wait = left_trig_in;
        static std::atomic<int> fb_said{ 0 };
        if (fb_said.fetch_add(1) < 40)
            spdlog::info("[FootPad] footbuttons: {}{}", foot_now ? "on foot: left X = weapon wheel (LB), left trigger = D-pad modifier" : "not on foot: left X and the left trigger as before",
                         is_left_a_button_down || left_trig_in ? " (a held left X / left trigger waits until let go)" : "");
    }
    if (!is_left_a_button_down) fb_x_wait = false;
    if (!left_trig_in) fb_lt_wait = false;

    // grapplepad (FarCry5Grapple.h; author 6 Dec): hanging on the grapple's
    // rope (the game's stance 3) the triggers are the game's RT / LT as pressed (its climb), the right stick's up / down climbs (never jump or
    // crouch: crouch is the game's B, which let go of the rope), the left stick is the game's own (the swing; no D-pad, walk basis or roomscale
    // push) and left X is B (let go), not the weapon wheel. Applied below where each of those is sent.
    fc5::grapple::Out rope{};
    float             gin_rope_thumb = 0.0f;   // ropehands: the player climbs with a trigger or the stick
    float             rope_swing     = 0.0f;   // ropeswing
    bool              rope_over      = false;  // ropeledge
    float             suit_x = 0.0f, suit_y = 0.0f;     // suitarms
    bool              suit_fly = false;                 // the arms steer, not the thumbstick
    bool              vault_a = false, vault_ahead = false;   // vaulthands
    float             chute_x = 0.0f, chute_y = 0.0f;   // chutehands: the left stick's
    bool              hook_claim[2]{};                  // hookthrow, rope to rope
    bool              acts_a = false, acts_b = false, acts_y = false;   // handacts
    WORD              acts2_btn = 0;                    // handacts, second part: its buttons
    bool              acts2_torch = false;
    int               acts2_chain = 0;
    static std::atomic<bool> s_stick_b{ false }, s_fishing{ false };    // (from the last poll)
    {
        fc5::grapple::In gin{};
        gin.allowed = FarCry5Stereo::Get()->motion_enabled() && !FarCry5Stereo::Get()->flat_screen_on() && !FarCry5Stereo::Get()->in_any_vehicle() && !load_block;
        gin.ltrig   = !load_block && is_action_active(m_action_trigger, left_joystick);
        gin.rtrig   = !load_block && is_action_active(m_action_trigger, right_joystick);
        const auto ra = axis_of(right_joystick);
        gin.rsx     = ra.x;
        gin.rsy     = ra.y;
        gin.left_x  = !load_block && is_left_a_button_down && !fc5::ladder::rope_on();   // ropehands: both hands open lets go instead
        rope        = fc5::grapple::poll(gin);
        if (rope.rt > 40 || rope.lt > 40) gin_rope_thumb = 1.0f;
        {   // ropelt: the trigger that goes down, alone: below 0, how far
            const int down = fc5::grapple::up_rt() ? rope.lt : rope.rt, up = fc5::grapple::up_rt() ? rope.rt : rope.lt;
            if (down > 40 && up <= 40) gin_rope_thumb = -std::max(0.35f, down / 255.0f);
        }
    }

    // ladderclimb (FarCry5Ladder.h, personal build): on a ladder the grips take hold and the hands climb; those grips are nothing else meanwhile.
    fc5::ladder::Climb::Out ladder{};
    {
        fc5::ladder::PadIn lin{};
        lin.allowed = FarCry5Stereo::Get()->motion_enabled() && !FarCry5Stereo::Get()->flat_screen_on() && !FarCry5Stereo::Get()->in_any_vehicle() && !load_block && is_hmd_active();
        const vr::VRInputValueHandle_t js[2]{ right_joystick, left_joystick };
        const int                      ix[2]{ get_right_controller_index(), get_left_controller_index() };
        for (int h = 0; h < 2; ++h) {
            lin.grip[h] = !load_block && grip_of(js[h]);
            if (ix[h] <= 0) continue;
            const glm::mat4 m = get_transform(ix[h]);
            lin.tracked[h]    = std::isfinite(m[3][1]) && (m[0][0] != 0.0f || m[1][1] != 0.0f || m[2][2] != 0.0f);
            lin.y[h]          = m[3][1];
            lin.x[h]          = m[3][0];
            lin.z[h]          = m[3][2];
        }
        if (is_hmd_active()) {   // ropeswing: level ahead of the head
            const glm::mat4 hm = get_transform(0);
            const float     l  = std::hypot(hm[2][0], hm[2][2]);
            if (std::isfinite(l) && l > 0.2f) {
                lin.fx = -hm[2][0] / l;
                lin.fz = -hm[2][2] / l;
            }
        }
        lin.thumb = axis_of(left_joystick).y;
        ladder    = fc5::ladder::poll(lin);
        // ropehands: the grapple's rope the same way; its climb is a trigger of the game's.
        lin.swing           = lin.thumb;
        lin.thumb           = gin_rope_thumb;
        {   // hookthrow, rope to rope: a grip that takes the hook is not the rope's
            const auto rv = fc5::ladder::rope_view();
            const bool grips[2]{ lin.grip[0], lin.grip[1] };
            for (int h = 0; h < 2; ++h) {
                const int o = 1 - h;
                hook_claim[h] = fc5::hookthrow::claim(h, rope.active && lin.allowed && lin.tracked[h] && lin.tracked[o] && fc5::ladder::rope_on(), grips[h], rv.on && rv.hold[o],
                                                      { lin.x[h], lin.y[h], lin.z[h] }, { lin.x[o], lin.y[o], lin.z[o] });
                if (hook_claim[h]) lin.grip[h] = false;
            }
        }
        const auto rope_h   = fc5::ladder::poll_rope(lin, rope.active);
        if (rope_h.push) {
            const uint8_t v = (uint8_t)std::lround(std::clamp(std::abs(rope_h.stick), 0.0f, 1.0f) * 255.0f);
            const bool    r = (rope_h.stick > 0.0f) == fc5::grapple::up_rt();
            rope.rt = r ? v : 0;
            rope.lt = r ? 0 : v;
        }
        rope_swing = rope_h.swing;
        rope_over  = rope_h.over;
        if (fc5::ladder::rope_on()) rope.b = rope_h.drop;   // both hands open: the game's B
        for (int h = 0; h < 2; ++h) {
            ladder.take[h]    = ladder.take[h] || rope_h.take[h] || hook_claim[h];
            ladder.grabbed[h] = ladder.grabbed[h] || rope_h.grabbed[h];
        }
        {   // vaulthands (FarCry5Vault.h)
            const auto&      st = FarCry5Stereo::Get();
            fc5::vault::Pad  vp{};
            vp.allowed = lin.allowed && !rope.active && !fc5::ladder::on_ladder() && !st->mounted_now();
            const int  o  = st->left_handed() ? 0 : 1;   // the hand without the weapon
            static std::atomic<bool> g_was[2]{}, g_use[2]{};   // grabhands: a grip that starts with the game's use prompt up is no hold on an edge
            for (int h = 0; h < 2; ++h) {
                if (!lin.grip[h]) g_was[h] = g_use[h] = false;
                else if (!g_was[h].exchange(true)) g_use[h] = fc5::acts2::on(fc5::acts2::kGrab) && fc5::acts2::prompt(2);
                vp.grip[h]    = lin.grip[h] && !hook_claim[h] && !g_use[h].load();
                vp.tracked[h] = lin.tracked[h];
                vp.y[h]       = lin.y[h];
                vp.ahead[h]   = lin.x[h] * lin.fx + lin.z[h] * lin.fz;
            }
            if (is_hmd_active()) {
                const glm::mat4 hm = get_transform(0);
                for (int h = 0; h < 2; ++h) { vp.y[h] -= hm[3][1]; vp.ahead[h] -= hm[3][0] * lin.fx + hm[3][2] * lin.fz; }   // from the head: a step or a crouch is no pull
            }
            vp.busy[o]    = st->two_hand_held() || st->scope_grabbed() || fc5::reload::mag_in_left_hand();
            const auto vo = fc5::vault::poll(vp);
            vault_a       = vo.a;
            vault_ahead   = vo.ahead;
            for (int h = 0; h < 2; ++h) {
                ladder.take[h]    = ladder.take[h] || vo.take[h];
                ladder.grabbed[h] = ladder.grabbed[h] || vo.grabbed[h];
                if (vo.fired) trigger_haptic_vibration(0.0f, 0.10f, 1.0f, 0.7f, js[h]);
                else if (fc5::vault::buzz(h)) trigger_haptic_vibration(0.0f, 0.03f, 1.0f, 0.25f, js[h]);
            }
        }
        {   // handacts (personal build v53, FarCry5HandActs.h)
            namespace ac = fc5::acts;
            static std::mutex mx;
            static ac::Pats   pats;
            static ac::Wrap   wrap;
            static ac::Zip    zip;
            static ac::Crouch crouch;
            static ac::HoldY  hold_y;
            static int        said = 0;
            std::scoped_lock  _{ mx };
            const auto&  st = FarCry5Stereo::Get();
            const double t  = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            const bool   playing = lin.allowed && !rope.active && !fc5::ladder::on_ladder() && !st->mounted_now() && fc5::lua::pause_byte() <= 0;
            const bool   gun = st->game_gun_out() && !fc5::gesture::slung(), hands_on = st->two_hand_held() || st->scope_grabbed() || fc5::reload::mag_in_left_hand();
            const int    o = st->left_handed() ? 0 : 1;   // the hand without the weapon
            const glm::mat4 hm = is_hmd_active() ? get_transform(0) : glm::mat4{ 1.0f };
            ac::Hands    ah{};
            ah.t    = t;
            ah.ok   = playing && !s_fishing.load();
            ah.head = { hm[3][0], hm[3][1], hm[3][2] };
            bool  can[2]{}, grips[2]{};
            float above[2]{};
            for (int h = 0; h < 2; ++h) {
                grips[h] = lin.grip[h] && !hook_claim[h] && !ladder.take[h];
                if (!lin.tracked[h]) continue;
                const glm::mat4 m  = get_transform(ix[h]);
                const glm::vec3 bk = glm::normalize(glm::vec3{ m[2] });
                ah.tracked[h] = std::isfinite(bk.x + bk.y + bk.z);
                ah.pos[h]     = { lin.x[h], lin.y[h], lin.z[h] };
                ah.back[h]    = { bk.x, bk.y, bk.z };
                ah.open[h]    = !grip_of(js[h]) && !is_action_active(m_action_trigger, js[h]);
                ah.busy[h]    = hands_on || hook_claim[h] || ladder.take[h] || fc5::hookthrow::holds(h);
                above[h]      = lin.y[h] - hm[3][1];
                can[h]        = !ah.busy[h] && (h == o || !gun) && !fc5::hookthrow::marker_shown();
            }
            const bool burning = fc5::lua::player_state(41) || fc5::lua::player_state(42);   // (the user's log of 27 Dec: on fire, the Y prompt up)
            static bool burning_was = false;
            if (burning != burning_was && said++ < 300) spdlog::warn("[Acts] smackhands: {}", burning ? "on fire" : "no longer on fire");
            burning_was = burning;
            if (ac::smack_on() && pats.step(ah, ac::hurt(), burning)) {
                hold_y.start(t);
                if (said++ < 300) spdlog::warn("[Acts] smackhands: patted out{}: the pad's Y held", burning ? " (on fire)" : "");
                for (int h = 0; h < 2; ++h) trigger_haptic_vibration(0.0f, 0.12f, 1.0f, 0.8f, js[h]);
            } else for (int h = 0; h < 2; ++h) if (pats.pat[h]) trigger_haptic_vibration(0.0f, 0.03f, 1.0f, 0.5f, js[h]);
            if (ac::wrap_on()) {
                ac::Hands wh = ah;
                wh.ok        = ah.ok && !fc5::acts2::carry_now();   // v59: not with a body on the shoulder
                const int w = wrap.step(wh, fc5::acts2::prompt(3));   // padglyph::Pad::Y
                {   // the bandage drawn (FarCry5Bandage.h)
                    const int b = std::abs(wrap.one[0].turned) >= std::abs(wrap.one[1].turned) ? 0 : 1;
                    if (w >= 0) fc5::bandage::note_done(w, t);
                    else fc5::bandage::note_wrap(std::abs(wrap.one[b].turned) > (fc5::acts2::prompt(3) ? 1.2f : 3.0f) ? b : -1, wrap.one[b].turned, t);
                }
                if (wrap.gave_up > 0.0f && said++ < 300) spdlog::warn("[Acts] wraphands: dropped after {:.1f} rounds", wrap.gave_up / 6.2832f);
                for (int h = 0; h < 2; ++h) if (wrap.tick[h]) trigger_haptic_vibration(0.0f, 0.04f, 1.0f, 0.4f, js[h]);
                if (w >= 0) {
                    hold_y.start(t);
                    if (said++ < 300) spdlog::warn("[Acts] wraphands: the {} hand wrapped the other arm: the pad's Y held (heal)", w ? "left" : "right");
                    for (int h = 0; h < 2; ++h) trigger_haptic_vibration(0.0f, 0.15f, 1.0f, 0.8f, js[h]);
                }
            }
            {
                const auto y = hold_y.step(t, playing, fc5::lua::player_state(39) || fc5::lua::player_state(40));
                acts_y       = y.y;
                if ((y.did || y.nothing) && said++ < 300) spdlog::warn("[Acts] the pad's Y: {}; states{}", y.did ? "the game does it" : "the game did nothing with it (full health, no medkit?)", fc5::acts2::states());
            }
            {
                const auto z = zip.step(t, playing && ac::zip_on() && !st->wheel_open(), grips, can, above, t - fc5::suit::g_speed_t.load() < 0.5 ? fc5::suit::g_ahead.load() : 0.0f);
                acts_a = z.a;
                for (int h = 0; h < 2; ++h) {
                    ladder.take[h]    = ladder.take[h] || z.take[h];
                    ladder.grabbed[h] = ladder.grabbed[h] || z.grabbed[h];
                    if (h == 0) fc5::acts2::zip_log(zip.riding);   // log only: the game's own hands on the cable
                    if (z.grabbed[h] && said++ < 300) spdlog::warn("[Acts] ziphands: the {} hand closed {:.2f} m over the head: A", h ? "left" : "right", above[h]);
                }
                if ((z.ride_on || z.dropped || z.ended) && said++ < 300) spdlog::warn("[Acts] ziphands: {} ({:.1f} m/s)", z.ride_on ? "riding" : z.dropped ? "let go in the ride: A" : "the ride is over", fc5::suit::g_ahead.load());
            }
            {
                const int  stance = fc5::lua::pawn_stance();
                const bool ok = playing && ac::crouch_on() && !fc5::bodyik::seated() && (hm[0][0] != 0.0f || hm[1][1] != 0.0f || hm[2][2] != 0.0f);
                crouch.down = ac::crouch_m();
                if (ac::take_recentred()) crouch.recentre(hm[3][1]);
                const auto c = crouch.step(t, ok, hm[3][1], stance, s_stick_b.load() && !is_right_joystick_click_down, std::hypot(axis_of(left_joystick).x, axis_of(left_joystick).y) > 0.3f,
                                           stance < 0 || stance > 1 || fc5::lua::pawn_in_air() == 1 || st->wheel_open());
                acts_b = c.b;
                ac::note_drop(ok ? crouch.drop() : 0.0f);
                if ((c.went_low || c.went_up || c.new_ref) && said++ < 300)
                    spdlog::warn("[Acts] bodycrouch: {} (the head {:.2f} m, standing {:.2f} m, the game's stance {})", c.went_low ? "down" : c.went_up ? "up" : "this height is the standing one now", hm[3][1], crouch.ref, stance);
            }
        }
        {   // handacts, second part (personal build v54, FarCry5HandActs2.h)
            namespace a2 = fc5::acts2;
            static std::mutex  mx;
            static a2::Grab    grab;
            static a2::Chain   chain;
            static a2::Revive  revive;
            static a2::Binoc   binoc;
            static a2::Point   point;
            static a2::Wave    wave;
            static a2::Map     map;
            static a2::Torch   torch;
            static bool        torch_was = false;
            std::scoped_lock   _{ mx };
            a2::prompt_log();
            const auto&  st = FarCry5Stereo::Get();
            const double t  = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            const int    w  = st->left_handed() ? 1 : 0, o = 1 - w;
            const bool   hands_on = st->two_hand_held() || st->scope_grabbed() || fc5::reload::mag_in_left_hand() || fc5::gesture::kept();
            const bool   idle = fc5::gesture::throw_phase() == fc5::gesture::ThrowPhase::Idle && !fc5::gesture::rock_shown() && !fc5::hookthrow::marker_shown();
            const glm::mat4 hm = is_hmd_active() ? get_transform(0) : glm::mat4{ 1.0f };
            const float  rl = std::hypot(hm[0][0], hm[0][2]);   // level, from the head's right side: good looking down too
            a2::In       in{};
            in.t    = t;
            in.ok   = lin.allowed && !rope.active && !fc5::ladder::on_ladder() && !st->mounted_now() && fc5::lua::pause_byte() <= 0 && !s_fishing.load() && !st->wheel_open() && std::isfinite(rl) && rl > 0.2f;
            in.gun  = st->game_gun_out() && !fc5::gesture::slung();   // (hanging on the chest it is in no hand)
            in.px   = a2::prompt(2);     // padglyph::Pad::X
            in.prs  = a2::prompt(11);    // padglyph::Pad::RSPress
            in.head = { hm[3][0], hm[3][1], hm[3][2] };
            in.low    = fc5::acts::head_drop() > 0.20f;
            in.mag    = fc5::reload::mag_in_left_hand();
            in.strike = fc5::lua::player_state(36) || fc5::lua::player_state(37);
            in.carry  = fc5::lua::player_state(77) || fc5::lua::player_state(78);
            if (in.ok) {
                in.right = { hm[0][0] / rl, 0.0f, hm[0][2] / rl };
                in.fwd   = { hm[0][2] / rl, 0.0f, -hm[0][0] / rl };
                in.look  = { -hm[2][0], -hm[2][1], -hm[2][2] };
            }
            const glm::vec3 hip{ fc5::gesture::hip_pose(hm, false)[3] };
            const glm::vec3 pouch{ fc5::gesture::throw_pose(hm, false)[3] };   // the grenades
            for (int h = 0; h < 2; ++h) {
                a2::Hand& a = in.h[h];
                a.grip  = lin.grip[h] && !hook_claim[h];
                a.trig  = is_action_active(m_action_trigger, js[h]);
                a.touch = a.trig || is_action_active(m_action_trigger_touch, js[h]);
                if (!lin.tracked[h]) continue;
                const glm::mat4 m = get_transform(ix[h]);
                const glm::vec3 p{ m[3] };
                a.pos     = { p.x, p.y, p.z };
                a.dir     = { -m[2][0], -m[2][1], -m[2][2] };
                a.tracked = std::isfinite(p.x + p.y + p.z);
                a.free    = a.tracked && idle && !hands_on && !ladder.take[h] && !hook_claim[h] && !fc5::hookthrow::holds(h) && (h == o || !in.gun);
                a.hip     = glm::length(p - hip);
                a.chest   = glm::length(p - pouch);
            }
            if (in.gun && in.h[0].tracked && in.h[1].tracked) {
                const float apart  = fc5::acts::len(in.h[0].pos - in.h[1].pos);
                in.h[o].by_gun     = fc5::vault::by_gun(o) || apart < 0.22f;   // v57: a pistol's second hand (behind or under the barrel's line)
                in.h[o].near_gun   = apart < 0.35f;
            }
            a2::In free_in = in;   // v59: lifting or carrying a body, the hands do nothing else (the log of 27 Dec: a companion sent off in the middle of it)
            free_in.ok     = in.ok && !a2::carry_now();
            auto pulse = [&](int h, float s, float v) { trigger_haptic_vibration(0.0f, s, 1.0f, v, js[h]); };
            {
                grab.use_on  = a2::on(a2::kGrab);
                grab.drag_on = a2::on(a2::kDrag);
                grab.take_on = a2::on(a2::kTake);
                const auto g = grab.step(in);
                if (g.x) acts2_btn |= XINPUT_GAMEPAD_X;
                if (g.rs) acts2_btn |= XINPUT_GAMEPAD_RIGHT_THUMB;
                for (int h = 0; h < 2; ++h) ladder.take[h] = ladder.take[h] || g.take[h];
                if (g.began) {
                    pulse(g.hand, 0.08f, 0.6f);
                    if (a2::say()) spdlog::warn("[Acts2] {}: the {} hand closed {:.2f} m ahead, {:.2f} m under the eyes; states{}", g.began == a2::Grab::kUse ? "grabhands (X held)" : g.began == a2::Grab::kDrag ? "dragbodies (stick click held)" : "takehands (stick click held)",
                                                g.hand ? "left" : "right", g.ahead, g.drop, a2::states());
                }
                if (g.ended && a2::say()) spdlog::warn("[Acts2] grabhands: over after {:.2f} s; states{}", g.held, a2::states());
                if (g.put_down && a2::say()) spdlog::warn("[Acts2] dragbodies: the hand opened: stick click; states{}", a2::states());
                const auto c = chain.step(in, a2::on(a2::kTake) && grab.chain(t), a2::prompt(6), a2::prompt(7), a2::prompt(5));
                acts2_chain  = c.press;
                for (int h = 0; h < 2; ++h) ladder.take[h] = ladder.take[h] || c.take[h];
                if (c.began) {
                    pulse(0, 0.08f, 0.6f);
                    pulse(1, 0.08f, 0.6f);
                    if (a2::say()) spdlog::warn("[Acts2] takehands: next kill: {}; states{}", c.began == 1 ? "pistol (LT)" : c.began == 2 ? "knife (RT)" : "grenade (RB)", a2::states());
                }
            }
            if (a2::on(a2::kReviveIt)) {
                const auto r = revive.step(free_in);
                if (r.x) acts2_btn |= XINPUT_GAMEPAD_X;
                if (r.push) for (int h = 0; h < 2; ++h) pulse(h, 0.05f, r.x ? 0.7f : 0.35f);
                if (r.began && a2::say()) spdlog::warn("[Acts2] revivehands: pushing, X held; states{}", a2::states());
            }
            if (a2::on(a2::kBinoc)) {
                const auto b = binoc.step(free_in, a2::binoc() > 1.05f, hands_on);
                if (b.up) acts2_btn |= XINPUT_GAMEPAD_DPAD_UP;
                if (b.opened || b.closed) for (int h = 0; h < 2; ++h) pulse(h, 0.05f, 0.4f);
                if ((b.opened || b.closed || b.none) && a2::say()) spdlog::warn("[Acts2] binochands: {}; states{}", b.opened ? "hands at the eyes: D-pad up" : b.closed ? "hands down: D-pad up" : "the game showed none", a2::states());
            }
            if (a2::on(a2::kPointIt)) {
                a2::In pt_in = free_in;   // v62: a hand closed on something stays that until it opens (28 Dec: a grab also sent the companion off, twice)
                for (int h = 0; h < 2; ++h) if (grab.o[h].k != a2::Grab::kNone) pt_in.h[h].free = false;
                const auto p = point.step(pt_in, in.px || in.prs);
                a2::set_pointing(p.pointing, p.aim_hand != w, p.sent);
                if (p.press) acts2_btn |= p.press == 1 ? XINPUT_GAMEPAD_DPAD_LEFT : XINPUT_GAMEPAD_DPAD_RIGHT;
                for (int h = 0; h < 2; ++h) ladder.take[h] = ladder.take[h] || p.take[h];
                if (p.began) {
                    pulse(p.hand, p.began == 1 ? 0.06f : 0.14f, 0.6f);
                    if (a2::say()) spdlog::warn("[Acts2] pointhands: companion {}, the laser {} {:.1f} m away{}, the game's aim {:.1f} deg from it; states{}", p.began, a2::point_ray().steer ? "from the finger" : "where the head looks",
                                                a2::point_ray().dist, a2::point_ray().hit ? "" : " (nothing met)", a2::point_ray().err, a2::states());
                }
                const auto v = wave.step(free_in);
                if (v.hold) acts2_btn |= v.hold == 1 ? XINPUT_GAMEPAD_DPAD_LEFT : XINPUT_GAMEPAD_DPAD_RIGHT;
                if (v.began) {
                    pulse(v.hand, 0.12f, 0.6f);
                    if (a2::say()) spdlog::warn("[Acts2] pointhands: waved: both called back; states{}", a2::states());
                }
            } else a2::set_pointing(false);
            if (a2::on(a2::kMap)) {
                const auto m = map.step(free_in);
                if (m.back) acts2_btn |= XINPUT_GAMEPAD_BACK;
                if (m.take) ladder.take[0] = ladder.take[1] = true;
                if (m.ready || m.fired) for (int h = 0; h < 2; ++h) pulse(h, m.fired ? 0.10f : 0.03f, m.fired ? 0.7f : 0.3f);
                if (m.fired && a2::say()) spdlog::warn("[Acts2] maphands: pulled apart: Back; states{}", a2::states());
            }
            {
                uint64_t   item = 0, entity = 0;
                const bool held = in.ok && in.gun && fc5::lua::equipped_item(item) && item == 0x00200751cbdd0d50ull;   // Weapons/Special/Repair_Torch
                a2::set_torch(held, in.h[w].dir);
                const float along = a2::torch_along(entity);
                acts2_torch       = torch.step(t, held && a2::on(a2::kTorch), along);
                if (acts2_torch != torch_was && a2::say()) spdlog::warn("[Acts2] torchhands: {} ({:.2f} m from entity {:x})", acts2_torch ? "close: burning" : "off", along, entity);
                torch_was = acts2_torch;
            }
            {   // heavyhands (personal build v55, FarCry5Heavy.h)
                static fc5::heavy::Swing heavy;
                const auto hv = heavy.step(in, w, fc5::heavy::on() && fc5::heavy::held(), in.h[o].trig, fc5::heavy::early(), fc5::heavy::hold_s());
                fc5::heavy::set_press(hv.press);
                if (hv.x) acts2_btn |= XINPUT_GAMEPAD_X;
                if (hv.began) fc5::heavy::note_swing();
                if (hv.readied) pulse(w, 0.06f, 0.5f);
                if (hv.began) pulse(w, 0.12f, 0.9f);
                if (hv.lost && a2::say()) spdlog::warn("[Heavy] dropped: {} (at most {:.1f} m/s, {:.1f} forwards)", hv.why, hv.top_v, hv.top_f);
                if (const int b = a2::breath_news()) pulse(w, b == 1 ? 0.05f : 0.03f, b == 1 ? 0.4f : 0.2f);   // scopebreath
                if ((hv.readied || hv.began) && a2::say())
                    spdlog::warn("[Heavy] {} ({:.1f} m/s, the hand {:+.2f} m ahead, {:+.2f} m under the eyes); states{}", hv.readied ? "wound up" : "swung", hv.v, hv.ahead, hv.drop, a2::states());
            }
        }
        {   // chutehands: under the open parachute (the game counts it as a vehicle)
            int        drv = -1, type = -1;
            const bool suit = fc5::lua::vehicle_state(drv, type) == 1 && (type == 2 || type == 6);
            lin.allowed     = FarCry5Stereo::Get()->motion_enabled() && !FarCry5Stereo::Get()->flat_screen_on() && !load_block && is_hmd_active();
            const float  head_y = is_hmd_active() ? get_transform(0)[3][1] : 0.0f;
            const bool   flying = suit && fc5::lua::player_state(25);
            bool         chute  = flying;
            {   // suitarms (FarCry5Suit.h)
                static std::mutex     sm;
                static fc5::suit::Kind kind;
                static fc5::suit::Arms arms;
                static int             kind_was = 0, said = 0;
                static double          said_t = 0.0;
                std::scoped_lock       _{ sm };
                const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
                chute = kind.step(t, flying, fc5::ladder::chute_view().rot_ok, is_right_a_button_down, is_left_joystick_click_down);
                static fc5::suit::Thumb thumb;
                static bool             fly_was = false;
                const float             sink = fc5::suit::g_sink.load(), ahead = fc5::suit::g_ahead.load();
                const float             pull = t - fc5::suit::g_speed_t.load() < 0.5 ? fc5::suit::glide_pull(sink, ahead) : 0.0f;
                static fc5::suit::Back back;   // v46
                static bool            on_was[2]{ true, true }, seen_was[2]{ true, true };
                bool                   c_on[2]{ lin.tracked[0], lin.tracked[1] }, c_valid[2]{ c_on[0], c_on[1] }, c_seen[2]{ c_on[0], c_on[1] };
                if (get_runtime()->is_openxr())
                    for (int h = 0; h < 2; ++h) {
                        if (ix[h] < 1 || ix[h] > 2) continue;
                        const auto& hd = get_runtime<runtimes::OpenXR>()->hands[ix[h] - 1];
                        const auto  fl = hd.location.locationFlags;
                        c_on[h]    = c_on[h] && hd.active;
                        c_valid[h] = c_on[h] && (fl & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
                        c_seen[h]  = c_valid[h] && (fl & XR_SPACE_LOCATION_POSITION_TRACKED_BIT) != 0;
                    }
                float hx[2]{ lin.x[0], lin.x[1] }, hy[2]{ lin.y[0], lin.y[1] }, hz[2]{ lin.z[0], lin.z[1] }, behind = 0.0f;
                if (is_hmd_active()) {   // level ahead from the head's right side: good looking straight down too
                    const glm::mat4 hm = get_transform(0);
                    const float     l  = std::hypot(hm[0][0], hm[0][2]);
                    if (std::isfinite(l) && l > 0.2f) behind = back.step(c_on, c_valid, c_seen, hx, hy, hz, hm[3][0], hm[3][1], hm[3][2], hm[0][2] / l, -hm[0][0] / l);
                }
                if (flying)
                    for (int h = 0; h < 2; ++h) {
                        if (c_on[h] != on_was[h]) spdlog::info("[Suit] the {} controller {}", h ? "left" : "right", c_on[h] ? "is back" : "switched off: the arms wait for it");
                        else if (c_on[h] && c_seen[h] != seen_was[h] && said < 1500) spdlog::info("[Suit] the {} controller {} the headset's sight, {:+.2f} m from the head's height", h ? "left" : "right", c_seen[h] ? "is back in" : "left", hy[h] - head_y);
                        on_was[h]   = c_on[h];
                        seen_was[h] = c_seen[h];
                    }
                arms.step(t, flying && !chute && lin.allowed && fc5::suit::g_on.load(), c_on, hx, hy, hz, head_y, pull, behind);
                const auto tl    = axis_of(left_joystick);
                const bool stick = thumb.step(arms.on, std::hypot(tl.x, tl.y));
                suit_fly         = arms.on && !stick;
                if (suit_fly != fly_was) spdlog::info("[Suit] {} (thumbstick {:+.2f} {:+.2f})", suit_fly ? "the arms steer" : arms.on ? "the thumbstick steers" : "the arms let go", tl.x, tl.y);
                fly_was = suit_fly;
                const int k = !flying ? 0 : chute ? 1 : 2;
                if (k != kind_was) spdlog::info("[Suit] {}", k == 0 ? "over" : k == 1 ? "the parachute" : "the wingsuit: arms out to the sides fly it");
                kind_was = k;
                if (arms.caught) for (int h = 0; h < 2; ++h) trigger_haptic_vibration(0.0f, 0.10f, 1.0f, 0.5f, js[h]);
                if (arms.on) {
                    suit_x = arms.x;
                    suit_y = fc5::suit::g_flip.load() ? -arms.y : arms.y;
                    if (t - said_t > 0.25 && said++ < 1500) {
                        said_t = t;
                        spdlog::info("[Suit] hands {:+.2f} right {:+.2f} left m from the head's height, {:.2f} m apart: stick {:+.2f} {:+.2f}{}; sinking {:.1f}, ahead {:.1f} m/s, glide pull {:.2f}, behind the back {:.2f}", hy[0] - head_y, hy[1] - head_y,
                                     std::hypot(hx[0] - hx[1], hz[0] - hz[1]), suit_x, suit_y, suit_fly ? "" : " (not sent: the thumbstick)", sink, ahead, pull, behind);
                    }
                }
            }
            const auto ch   = fc5::ladder::poll_chute(lin, chute, head_y);
            chute_x         = ch.x;
            chute_y         = ch.y;
            for (int h = 0; h < 2; ++h) {
                ladder.take[h]    = ladder.take[h] || ch.take[h];
                ladder.grabbed[h] = ladder.grabbed[h] || ch.grabbed[h];
            }
        }
        for (int h = 0; h < 2; ++h)
            if (ladder.grabbed[h]) trigger_haptic_vibration(0.0f, 0.06f, 1.0f, 0.45f, js[h]);
    }

    // One button layout (the F11 Layout tab; the "A jump, B reload, X interact, Y switch weapon" choice was removed 24 Oct, author).
    // drivebuttons: right A is the throttle and left X the brake there (no change of seat, no B but the double press's handbrake).
    if ((is_right_a_button_down && !btn_layout && !paused_a_wait) || prompt_a) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_A;
    }

    if ((is_left_a_button_down && !btn_layout && !foot_now) || btn.handbrake) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_B;
    }
    if (foot_now && is_left_a_button_down && !fb_x_wait.load() && !rope.active) {   // grapplepad: on the rope left X lets go (B, below); footbuttons: the weapon wheel (crouch: the right stick down, stickjump)
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    }

    const auto& b_button_left = !wants_swap ? m_action_b_button_left : m_action_b_button_right;
    const auto& b_button_right = !wants_swap ? m_action_b_button_right : m_action_b_button_left;

    const auto is_right_b_raw = !load_block && is_action_active_any_joystick(b_button_right);
    const auto is_left_b_raw = is_action_active_any_joystick(b_button_left);
    // popupesc (FarCry5Stereo::popup_esc_now): a press that starts while a tutorial pop-up has paused the game sends Esc, the
    // pop-up's only key, and is not the pad's Y (nor RB with the left grip) until released.
    // (Atomics: the game's polls and the virtual pad's updates both come here; one of them takes the press.)
    static std::atomic<bool> right_b_was{ false }, right_b_esc{ false };
    if (is_right_b_raw) {
        if (!right_b_was.exchange(true)) {
            const bool esc = FarCry5Stereo::Get()->popup_esc_now();
            right_b_esc    = esc;
            if (esc) FarCry5Stereo::Get()->popup_esc_tap();
        }
    } else {
        right_b_was = false;
        right_b_esc = false;
    }
    // Personal build: on foot with the weapon in the left hand, left Y is the weapon hand's button (magazine, heal, the throw with the modifier) and
    // right B the other one (the pad's X). One held when they change places does nothing until let go. A pop-up's Esc stays right B.
    static std::atomic<bool> b_swap_was{ false }, rb_wait{ false }, lb_wait{ false };
    const bool b_swap = !load_block && FarCry5Stereo::Get()->left_handed() && !FarCry5Stereo::Get()->flat_screen_on() && !FarCry5Stereo::Get()->in_any_vehicle();
    if (b_swap_was.exchange(b_swap) != b_swap) {
        rb_wait = is_right_b_raw;
        lb_wait = is_left_b_raw;
        static std::atomic<int> bs_said{ 0 };
        if (bs_said.fetch_add(1) < 40) spdlog::info("[Pad] reload button: {}", b_swap ? "the weapon is in the left hand: left Y (right B is the pad's X)" : "right B");
    }
    if (!is_right_b_raw) rb_wait = false;
    if (!is_left_b_raw) lb_wait = false;
    const bool phys_right_b           = is_right_b_raw && !right_b_esc.load() && !rb_wait.load();
    const bool phys_left_b            = is_left_b_raw && !lb_wait.load();
    const auto is_right_b_button_down = b_swap ? phys_left_b : phys_right_b;   // the weapon hand's
    const auto is_left_b_button_down  = b_swap ? phys_right_b : phys_left_b;

    // bheal (manualreload38, default on; author 3 Nov 12:00): right B is the pad's Y only
    // once held past a quick press, then for at least bhealms ms (heal, never the game's previous weapon).
    // menubinstant (FarCry5Reload.cpp): on the game's menu screen (the store, the pause menu, the map) the pad's Y at the press.
    const bool menu_b_now = FarCry5Stereo::Get()->flat_screen_on();
    if (fc5::reload::b_heal_only() ? fc5::reload::b_heal_y(is_right_b_button_down, menu_b_now) : is_right_b_button_down) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_Y;
    }
    // vehbreload (FarCry5Reload.cpp; author 16 Nov 14:39): in a vehicle seat with no manual
    // reload (driving a real vehicle, or a passenger / gun seat with ridegun) and a weapon in the hands, a quick right B (bheal: let go within
    // reloadtap ms, not a heal nor the throw) taps the game's reload, pad X, for 150 ms. Short on purpose: pad X held is the game's exit from the
    // vehicle, and held 350 ms or more it is the change to the sidearm (reload_button_pass). The quick press is taken here at every poll, so one
    // made on foot is never used later in a vehicle. (Atomics: the game's polls and the virtual pad's updates both come here.)
    {
        static std::atomic<int64_t> vbr_until{ 0 };
        static std::atomic<int>     vbr_said{ 0 };
        const int64_t vbr_now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (fc5::reload::b_quick_taken()) {
            const auto& st      = FarCry5Stereo::Get();
            const bool  drv_ok  = st->in_vehicle() && veh_type_now >= 0 && veh_type_now != 2 && veh_type_now != 6;   // not the paraglider or wingsuit
            const bool  seat_ok = drv_ok || st->ride_gun_now();
            const bool  gun     = st->game_gun_out();
            if (seat_ok && gun && !load_block && fc5::reload::veh_b_reload()) {
                vbr_until = vbr_now + 150;
                if (vbr_said.fetch_add(1) < 40)
                    spdlog::info("[Pad] vehbreload: quick right B {} (vehicle type {}): the game's reload (pad X tapped 150 ms)", drv_ok ? "driving" : "in a passenger or gun seat",
                                 veh_type_now);
            } else if (seat_ok && vbr_said.fetch_add(1) < 40) {
                spdlog::info("[Pad] vehbreload: quick right B in a vehicle: no reload ({})", !fc5::reload::veh_b_reload() ? "vehbreload off" : !gun ? "no weapon in the hands" : "loading");
            }
        }
        if (vbr_now < vbr_until.load()) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_X;
    }

    // reloadbuttonguard (FarCry5Reload.cpp): held back during a manual reload step until held; reloadbutton: the game's reload, shown, followed.
    if (fc5::reload::reload_button_pass(is_left_b_button_down)) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_X;
    }


    {
        if (is_left_joystick_click_down) {
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_LEFT_THUMB;
        }

        if (is_right_joystick_click_down) {
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_RIGHT_THUMB;
        }
    }


    static std::atomic<bool> pass_wait[2]{};   // right, left
    const bool left_trigger_raw  = !load_block && is_action_active(m_action_trigger, left_joystick);
    const bool right_trigger_raw = !load_block && (is_action_active(m_action_trigger, right_joystick) || fc5::drive::trig_test());   // drivetrigtest (test)
    // grabhand (FarCry5Gesture.h, personal build): the hand that takes a weapon is the weapon hand, decided before anything reads the roles.
    if (is_hmd_active()) {
        const int  li = get_left_controller_index(), ri = get_right_controller_index();
        const auto hm = get_transform(0), lm = li > 0 ? get_transform(li) : glm::mat4{ 0.0f }, rm = ri > 0 ? get_transform(ri) : glm::mat4{ 0.0f };
        auto       ok = [](const glm::mat4& m) { return std::isfinite(m[3][0]) && (m[0][0] != 0.0f || m[1][1] != 0.0f || m[2][2] != 0.0f); };
        const bool l0 = FarCry5Stereo::Get()->left_handed();
        if (ok(hm)) {
            const bool l1 = fc5::gesture::hand_pick(!load_block && !ladder.take[1] && grip_of(left_joystick), !load_block && !ladder.take[0] && grip_of(right_joystick), l0, hm, glm::vec3{ lm[3] }, ok(lm), glm::vec3{ rm[3] }, ok(rm),
                                                          fc5::reload::mag_in_left_hand() || FarCry5Stereo::Get()->scope_grabbed());
            if (l1 != l0) {
                pass_wait[0] = right_trigger_raw;   // handpass: a trigger held while the hands change roles neither fires nor is the modifier until let go
                pass_wait[1] = left_trigger_raw;
                FarCry5Stereo::Get()->set_left_handed(l1);
            }
        }
    }
    if (!right_trigger_raw) pass_wait[0] = false;
    if (!left_trigger_raw) pass_wait[1] = false;
    const bool right_trigger_side = right_trigger_raw && !pass_wait[0].load(), left_trigger_side = left_trigger_raw && !pass_wait[1].load();
    // On foot the weapon hand's trigger fires, the other's is the modifier: left-handed, the two change places (the mod fired with the right one).
    const bool trig_swap = foot_now && FarCry5Stereo::Get()->left_handed();
    const auto is_left_trigger_down = trig_swap ? right_trigger_side : left_trigger_side;
    const auto is_right_trigger_down = trig_swap ? left_trigger_side : right_trigger_side;
    // fishing (FarCry5Fishing.h; author 27 Nov): with a fishing rod in the hands on foot, the left trigger (fishreeltrigger) or the other hand
    // turning a crank near the rod (fishcrank) is the game's reel (LT), and a flick of the rod back then forward the cast (RT, fishcast). The left
    // trigger is then neither the D-pad modifier (footbuttons) nor LB.
    const auto fish        = FarCry5Stereo::Get()->fish_poll(is_left_trigger_down, is_right_trigger_down);
    const bool fish_ltrig  = fish.active && fish.ltrig_taken;
    s_fishing              = fish.active;   // handacts: the reel's crank is no bandage
    // Body gestures (FarCry5Gesture.cpp): a grip press that starts in a gesture's zone (the weapon hand at its shoulder:
    // switch weapon) taps the gesture's pad buttons, and that press is not the grip's usual action until released.
    const auto is_left_grip_raw  = !load_block && !ladder.take[1] && grip_of(left_joystick);    // (ladderclimb: not while it holds the ladder)
    const auto is_right_grip_raw = !load_block && !ladder.take[0] && grip_of(right_joystick);
    // drivepadecho (FarCry5Drive.cpp, test): the presses the runtime reports, against what the virtual pad sent just before.
    fc5::drive::echo_read((is_right_a_button_down ? fc5::drive::kEchoRA : 0u) | (is_left_a_button_down ? fc5::drive::kEchoLX : 0u) |
                          (is_right_b_raw ? fc5::drive::kEchoRB : 0u) | (is_left_b_raw ? fc5::drive::kEchoLY : 0u) |
                          (is_right_trigger_down ? fc5::drive::kEchoRT : 0u) | (is_left_trigger_down ? fc5::drive::kEchoLT : 0u) |
                          (is_right_grip_raw ? fc5::drive::kEchoRG : 0u) | (is_left_grip_raw ? fc5::drive::kEchoLG : 0u));
    {
        // fingergrip: the index and the thumb follow the real ones (trigger pressed / touched; the thumb on a face button,
        // the thumbrest, or moving or pressing the stick).
        auto thumb_on = [&](vr::VRActionHandle_t a, vr::VRActionHandle_t b, vr::VRActionHandle_t rest, vr::VRInputValueHandle_t j) {
            const auto s = axis_of(j);
            return is_action_active(a, j) || is_action_active(b, j) || is_action_active(rest, j) || is_action_active(m_action_joystick_click, j) ||
                   std::abs(s.x) > 0.2f || std::abs(s.y) > 0.2f;
        };
        FarCry5Stereo::Get()->finger_inputs(right_trigger_side || fc5::hookthrow::holds(0), left_trigger_side || fc5::hookthrow::holds(1),   /* hookrope: a whole fist round the rope */ is_action_active(m_action_trigger_touch, right_joystick),
                                            is_action_active(m_action_trigger_touch, left_joystick),
                                            thumb_on(m_action_a_button_touch_right, m_action_b_button_touch_right, m_action_thumbrest_touch_right, right_joystick),
                                            thumb_on(m_action_a_button_touch_left, m_action_b_button_touch_left, m_action_thumbrest_touch_left, left_joystick));
    }
    const bool lh                = FarCry5Stereo::Get()->left_handed();
    // dpadear (FarCry5Stereo::left_grip_at_ear; author 7 Nov 14:08): the left grip is the modifier (a stick as
    // the D-pad, + right B, + menu, + left stick click, and B as the throw for reloadmanual) only for a press that starts with the left controller at
    // the left ear / eye, until it is let go. Elsewhere it grabs, holds, brakes or descends. padsim old: as before.
    const bool dpad_ear          = FarCry5Stereo::Get()->dpad_ear_on() && !pad_sim.old;
    const bool left_at_ear       = FarCry5Stereo::Get()->left_grip_at_ear(is_left_grip_raw);
    // footbuttons: on foot the left trigger held is the modifier too: a stick as the D-pad (11 Nov) and, from author 12 Nov 17:30 ("Some dpad like
    // when the weapon wheel was open only work with the old left grip to head. Have all dpad work with the new left grip"; his 14:27:35 log: the
    // wheel open, the left grip at the ear + right B for RB), + right B (RB: the throw) and + the menu button (the map). Not the flat screen's
    // toggle (+ left stick click is sprint with a trigger held): that stays the grip's.
    const bool lt_mod            = foot_now && is_left_trigger_down && !fb_lt_wait.load() && !fish_ltrig && !rope.active && !FarCry5Stereo::Get()->scope_grabbed();   // fishing: the left trigger reels; grapplepad: climbs
    // reloadmanual (FarCry5Reload.cpp): right B and the throw's modifier (the left grip, or on foot the left trigger) go to the gestures too: a
    // quick B press with a listed weapon in hand drops its magazine and is not the pad's Y (gesture.y_off below).
    const auto gesture           = FarCry5Stereo::Get()->gesture_poll(lh ? is_left_grip_raw : is_right_grip_raw, lh ? is_right_grip_raw : is_left_grip_raw,
                                                                      is_right_b_button_down,
                                                                      (lh ? is_right_grip_raw : is_left_grip_raw && (!dpad_ear || left_at_ear)) || lt_mod);
    // menubinstant: no hold-back on the menu screen (a listed gun on the sling would otherwise keep the store's Y from the game).
    if (gesture.y_off && !menu_b_now) pXinputGamepad->wButtons &= ~XINPUT_GAMEPAD_Y;
    const int  left_role         = lh ? fc5::gesture::kWeaponHand : fc5::gesture::kOtherHand;
    const int  right_role        = lh ? fc5::gesture::kOtherHand : fc5::gesture::kWeaponHand;
    if (gesture.buzz[left_role] > 0.0f) trigger_haptic_vibration(0.0f, gesture.buzz_s[left_role], 1.0f, gesture.buzz[left_role], left_joystick);
    if (gesture.buzz[right_role] > 0.0f) trigger_haptic_vibration(0.0f, gesture.buzz_s[right_role], 1.0f, gesture.buzz[right_role], right_joystick);
    // drive (FarCry5Drive.cpp; F11 Experimental > Gesture driving): while driving, a grip pressed at the wheel, the handlebars or the stick holds it
    // until let go; that grip is not its usual action meanwhile (the left grip does not brake nor act as the modifier).
    const auto drive = FarCry5Stereo::Get()->drive_poll(is_right_grip_raw, is_left_grip_raw);
    if (drive.buzz[fc5::drive::kRight] > 0.0f) trigger_haptic_vibration(0.0f, 0.08f, 1.0f, drive.buzz[fc5::drive::kRight], right_joystick);
    if (drive.buzz[fc5::drive::kLeft] > 0.0f) trigger_haptic_vibration(0.0f, 0.08f, 1.0f, drive.buzz[fc5::drive::kLeft], left_joystick);
    // mountedhands (FarCry5Mounted.cpp): on foot on a mount the grips hold the handles (read raw by drive_poll above); neither is its usual
    // action there (the left grip no modifier or brake, the right grip no LT). A hand just put on its handle buzzes once.
    const bool mounted_grips            = FarCry5Stereo::Get()->mounted_grips_taken();
    for (int ms = 0; ms < 2; ++ms)
        if (const float mb = FarCry5Stereo::Get()->mounted_buzz(ms); mb > 0.0f) trigger_haptic_vibration(0.0f, 0.06f, 1.0f, mb, ms == 0 ? right_joystick : left_joystick);
    // hornhands, doorhands (personal build v54, FarCry5HandActs2.h): a hand on the middle of the wheel; the left hand on the door, pushed outwards.
    bool door_grip = false;
    {
        namespace a2 = fc5::acts2;
        static std::mutex mx;
        static a2::Horn   horn;
        static a2::Door   door;
        static bool       horn_was = false;
        std::scoped_lock  _{ mx };
        const auto&  st = FarCry5Stereo::Get();
        const double t  = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        int          drv = -1, type = -1;
        const bool   in_car = !load_block && is_hmd_active() && st->motion_enabled() && !st->flat_screen_on() && fc5::lua::vehicle_state(drv, type) == 1 && type >= 0 && type != 2 && type != 6 && fc5::lua::pause_byte() <= 0;
        const int    ix[2]{ get_right_controller_index(), get_left_controller_index() };
        const glm::mat4 hm = is_hmd_active() ? get_transform(0) : glm::mat4{ 1.0f };
        const float  rl = std::hypot(hm[0][0], hm[0][2]);
        fc5::drive::View v{};
        const bool   wheel = in_car && drv != 0 && a2::on(a2::kHorn) && fc5::drive::control(v) && v.style == fc5::drive::kWheel;
        bool         honk = false;
        fc5::acts::V3 left_rel{};
        bool         left_ok = false;
        for (int h = 0; h < 2; ++h) {
            glm::vec3 p{ 0.0f };
            bool      ok = false;
            if (ix[h] > 0) {
                const glm::mat4 m = get_transform(ix[h]);
                p  = glm::vec3{ m[3] };
                ok = std::isfinite(p.x + p.y + p.z) && (m[0][0] != 0.0f || m[1][1] != 0.0f || m[2][2] != 0.0f);
            }
            const glm::vec3 q = p - v.centre;
            if (horn.step(h, wheel && ok && !(h == 0 && st->game_gun_out()), drive.held[h], { q.x, q.y, q.z }, { v.n.x, v.n.y, v.n.z }, v.radius)) honk = true;
            if (h == 1) { left_ok = ok; left_rel = { p.x - hm[3][0], p.y - hm[3][1], p.z - hm[3][2] }; }
        }
        if (honk) acts2_btn |= XINPUT_GAMEPAD_RIGHT_THUMB;
        if (honk != horn_was && honk) {
            for (int h = 0; h < 2; ++h) if (horn.on[h]) trigger_haptic_vibration(0.0f, 0.06f, 1.0f, 0.5f, h ? left_joystick : right_joystick);
            if (a2::say()) spdlog::warn("[Acts2] hornhands: the {} hand on the wheel's middle (vehicle type {})", horn.on[1] ? "left" : "right", type);
        }
        horn_was = honk;
        const auto d = door.step(t, in_car && a2::on(a2::kDoor) && left_ok && rl > 0.2f, is_left_grip_raw && !gesture.grip_taken[left_role], drive.held[fc5::drive::kLeft], drive.dist[fc5::drive::kLeft], left_rel,
                                 rl > 0.2f ? fc5::acts::V3{ hm[0][0] / rl, 0.0f, hm[0][2] / rl } : fc5::acts::V3{ 1.0f, 0.0f, 0.0f });
        door_grip = d.take;
        if (d.x) acts2_btn |= XINPUT_GAMEPAD_X;
        if (d.took || d.fired) trigger_haptic_vibration(0.0f, d.fired ? 0.12f : 0.05f, 1.0f, d.fired ? 0.7f : 0.35f, left_joystick);
        if (d.fired && a2::say()) spdlog::warn("[Acts2] doorhands: the door pushed: X held 0.9 s (vehicle type {}, seat driver {}); states{}", type, drv, a2::states());
    }
    const auto is_left_grip_button_down = is_left_grip_raw && !door_grip && !gesture.grip_taken[left_role] && !drive.grip_taken[fc5::drive::kLeft] && !mounted_grips;
    const auto is_right_grip_down       = is_right_grip_raw && !gesture.grip_taken[right_role] && !drive.grip_taken[fc5::drive::kRight] && !mounted_grips;
    // Two-handed grip: the camera code grabs the weapon when the left grip is pressed at
    // the weapon. While the left hand holds it, the grip's other functions (left stick as
    // D-pad, grip combos) are suspended, so you can still walk and shoot.
    static std::chrono::steady_clock::time_point left_grip_pressed_at{};
    static bool                                  left_grip_was_down = false;
    const auto                                   input_now          = std::chrono::steady_clock::now();
    if (is_left_grip_button_down && !left_grip_was_down) {
        left_grip_pressed_at = input_now;
    }
    left_grip_was_down          = is_left_grip_button_down;
    // The two-handed hold (FarCry5Stereo) takes the off hand's grip; while it holds, the grip is not a modifier.
    FarCry5Stereo::Get()->set_other_grip(FarCry5Stereo::Get()->left_handed() ? is_right_grip_down : is_left_grip_button_down);
    // A press is no modifier until the two-handed hold has decided on it (one frame later in update_motion; 150 ms
    // when the motion code is not running): the first polls of a grab sent the D-pad (author 17 Oct 21:12, the
    // binoculars toggled at each grab while sprinting).
    const bool grab_attempt     = !pad_sim.old && !FarCry5Stereo::Get()->other_grip_decided() &&
                              input_now - left_grip_pressed_at < std::chrono::milliseconds(150);
    // gripnearweapon (FarCry5Stereo, author 5 Nov 16:45): a press of the left grip near the weapon in hand is the weapon's, held with two hands
    // or not (a gun with no second-hand grip too): no D-pad and no grip combos until it is released. Right-handed only (left-handed, the
    // other hand is the right one).
    const bool grip_near_weapon  = !lh && FarCry5Stereo::Get()->other_grip_near_weapon();
    // is_left_grip_free: not the weapon's (the brake / descend below); is_left_grip_down: the modifier (dpadear: only a press at the ear).
    const bool scope_grab        = FarCry5Stereo::Get()->scope_grabbed();   // scopegrab: that grip holds the scope
    if (const float sb = FarCry5Stereo::Get()->scope_grab_buzz(); sb > 0.0f) trigger_haptic_vibration(0.0f, 0.05f, 1.0f, sb, lh ? right_joystick : left_joystick);
    const auto is_left_grip_free = is_left_grip_button_down && !(scope_grab && !lh) && !FarCry5Stereo::Get()->two_hand_held() && !grip_near_weapon && !grab_attempt;
    const auto is_left_grip_down = is_left_grip_free && (!dpad_ear || left_at_ear);
    // The modifier: the left grip (dpadear: pressed at the ear) or, on foot, the left trigger (footbuttons; lt_mod above).
    const bool dpad_mod = is_left_grip_down || (lt_mod && !fc5::gesture::rock_mod_off());   // a stick is the D-pad (from its centre on)
    // + right B: RB. With the trigger, not while the other hand's grip is a gesture's or the reload's (its magazine, its handle: B is the reload's
    // then, as with the grip, which is no modifier while it holds them), and only for a B press that starts with the trigger held (as the reload
    // decides whose a B press is when it starts): a trigger pressed during a heal (B held) does not throw.
    // (Atomics: the game's polls and the virtual pad's updates both come here.)
    static std::atomic<bool> lt_b_was{ false }, lt_b_on{ false };
    if (is_right_b_button_down) {
        if (!lt_b_was.exchange(true)) lt_b_on = lt_mod && !gesture.grip_taken[fc5::gesture::kOtherHand];
    } else {
        lt_b_was = false;
        lt_b_on  = false;
    }
    const bool lt_b     = lt_b_on.load() && lt_mod;   // until the trigger or B is let go
    {
        // dpadear: a short buzz on the left hand when a press at the ear becomes the modifier (so you know the D-pad is on).
        static std::atomic<bool> mod_was{ false };
        if (is_left_grip_down != mod_was.exchange(is_left_grip_down) && is_left_grip_down && dpad_ear)
            trigger_haptic_vibration(0.0f, 0.05f, 1.0f, 0.35f, left_joystick);
    }
    // vehtriggers left (FarCry5VehTransition.cpp): driving, the left hand drives (left trigger throttle, left grip brake) and the right hand
    // shoots (right trigger = LB); the right grip sends nothing (it holds the weapon). The left grip stays the modifier for the right stick
    // (D-pad), right B (throw / rockets) and the menu button (map), but the left stick keeps steering while it brakes.
    const bool veh_left = FarCry5Stereo::Get()->veh_triggers_swapped();
    // A stick already pushed when the grip becomes the modifier (walking or turning while reaching for the gun, or the
    // hold ending while walking) keeps its own use until it comes back to the centre; then it is the D-pad.
    static bool grip_mod_was = false, grip_dpad_left = false, grip_dpad_right = false;
    {
        const auto la      = axis_of(m_left_joystick);
        const auto ra      = axis_of(right_joystick);
        const bool l_centre = std::abs(la.x) < 0.3f && std::abs(la.y) < 0.3f;
        const bool r_centre = std::abs(ra.x) < 0.3f && std::abs(ra.y) < 0.3f;
        if (!dpad_mod) {
            grip_dpad_left = grip_dpad_right = false;
        } else if (!grip_mod_was) {
            grip_dpad_left  = l_centre;
            grip_dpad_right = r_centre;
        } else {
            grip_dpad_left  = grip_dpad_left || l_centre;
            grip_dpad_right = grip_dpad_right || r_centre;
        }
        grip_mod_was = dpad_mod;
        if (pad_sim.old) grip_dpad_left = grip_dpad_right = dpad_mod;
        // gesturemisswalk: a grip pressed just outside a gesture zone (a missed grab) leaves the left stick walking.
        if (gesture.miss_press[left_role]) grip_dpad_left = false;
        if (veh_left) grip_dpad_left = false;   // vehtriggers left: braking with the left grip, the left stick still steers
    }


    if(!Framework::s_fc5_test_mode.load() && ((is_left_joystick_click_down && is_left_grip_down) || (GetAsyncKeyState(VK_F12) & 1))) {
        static std::chrono::steady_clock::time_point m_last_grip_click = std::chrono::steady_clock::now();
        if(std::chrono::steady_clock::now() - m_last_grip_click > std::chrono::milliseconds(500)) {
            m_last_grip_click                           = std::chrono::steady_clock::now();
            auto& flatScreen = ModSettings::g_internalSettings.forceFlatScreen;
            flatScreen = !flatScreen;
        }
    }

    const auto system_button_down = is_action_active_any_joystick(m_action_system_button);
    // drivemenu (FarCry5Drive.h; author 7 Nov 12:02): in a vehicle, any seat (drivemenu all: on foot too), the menu button alone is the map on a short
    // press (the pad's Back, tapped 120 ms when it is let go before drivemenuhold ms) and the pause menu on a long one (Start from drivemenuhold
    // ms on, while held). While the pause menu a long press opened is up, a short press closes it (Start). Left grip + menu stays the map at
    // once (Back while held). The map or a menu opened from a vehicle keeps the vehicle's rule until play is back in 3D. Elsewhere, or
    // drivemenu off: Start, and left grip + menu Back, while held, as before. footbuttons: on foot the left trigger held when the menu button
    // goes down counts as the left grip (menu_trig, decided at the press: the map coming up ends "on foot", and the press must stay Back).
    // (A mutex: the game's polls and the virtual pad's updates both come here; each press is timed once for both.)
    WORD menu_buttons = 0;
    {
        using mclock = std::chrono::steady_clock;
        static std::mutex         menu_mx;
        std::scoped_lock          menu_lk{ menu_mx };
        static mclock::time_point menu_down_t{}, menu_tap_t{}, menu_last{}, menu_paused_t{};
        static bool               menu_was = false, menu_classic = false, menu_grip = false, menu_timed = false, menu_long = false;
        static bool               menu_veh = false, menu_paused = false, menu_paused_seen = false, menu_trig = false;
        static WORD               menu_tap = 0;
        const auto                mnow   = mclock::now();
        const int                 mmode  = fc5::drive::menu_mode();
        const bool                mflat  = FarCry5Stereo::Get()->flat_screen_on();
        if (!mflat) menu_veh = FarCry5Stereo::Get()->in_any_vehicle();   // the map or a menu opened from a vehicle keeps the vehicle's rule
        const bool                mtimed = mmode == 2 || (mmode == 1 && menu_veh);
        if (mnow - menu_last > std::chrono::milliseconds(500)) {   // no polls for a while (the F11 menu, a load): nothing pending; a button
            menu_was = menu_classic = menu_grip = menu_timed = menu_long = menu_trig = false;   // held now counts as a new press
            menu_tap     = 0;
        }
        menu_last = mnow;
        if (menu_paused) {   // the pause menu the long press opened: up on the flat screen, then gone (or never shown within 3 s)
            if (mflat) menu_paused_seen = true;
            else if (menu_paused_seen || mnow - menu_paused_t > std::chrono::seconds(3)) menu_paused = menu_paused_seen = false;
        }
        if (system_button_down && !menu_was) {   // a new press: its rule is decided now
            menu_trig    = lt_mod;
            menu_classic = !mtimed;
            menu_grip    = mtimed && (is_left_grip_down || menu_trig);
            menu_timed   = mtimed && !is_left_grip_down && !menu_trig;
            if (menu_trig && !is_left_grip_down) {
                static int trig_said = 0;
                if (trig_said++ < 30) spdlog::info("[Pad] menu button with the left trigger held (footbuttons): Back (the map) while held");
            }
            menu_long    = false;
            menu_down_t  = mnow;
            menu_tap     = 0;
        }
        menu_was = system_button_down;
        if (!system_button_down) menu_classic = menu_grip = menu_trig = false;
        if (menu_classic) {
            menu_buttons = is_left_grip_down || menu_trig ? XINPUT_GAMEPAD_BACK : XINPUT_GAMEPAD_START;
        } else if (menu_grip) {
            menu_buttons = XINPUT_GAMEPAD_BACK;
        } else if (menu_timed) {
            const auto held = std::chrono::duration_cast<std::chrono::milliseconds>(mnow - menu_down_t).count();
            if (system_button_down) {
                if (!menu_long && held >= fc5::drive::menu_hold_ms()) {
                    menu_long        = true;
                    menu_paused      = !menu_paused;   // Start opens the pause menu, or closes the one a long press opened
                    menu_paused_seen = false;
                    menu_paused_t    = mnow;
                    spdlog::info("[Pad] drivemenu: menu button held {} ms: {} (Start)", held, menu_paused ? "the pause menu" : "closes the pause menu");
                }
                if (menu_long) menu_buttons = XINPUT_GAMEPAD_START;
            } else {
                menu_timed = false;
                if (!menu_long) {
                    menu_tap   = menu_paused ? XINPUT_GAMEPAD_START : XINPUT_GAMEPAD_BACK;
                    menu_tap_t = mnow;
                    spdlog::info("[Pad] drivemenu: menu button let go after {} ms: {}", held,
                                 menu_paused ? "closes the pause menu (Start)" : mflat ? "Back (on the flat screen: closes the map)" : "the map (Back)");
                    menu_paused = menu_paused_seen = false;
                }
            }
        }
        if (menu_tap != 0) {
            if (mnow - menu_tap_t < std::chrono::milliseconds(120)) menu_buttons |= menu_tap;
            else menu_tap = 0;
        }
    }
    pXinputGamepad->wButtons &= ~(XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK);
    pXinputGamepad->wButtons |= menu_buttons;

    // Right grip: LT in a vehicle (brake / reverse; with vehtriggers left the left grip, below) and on the flat screen. Right trigger: RT (fire, throttle).
    // On foot LT is aim down sights, which narrows the game camera the game culls with: the grip never sends it there
    // ("Right grip aims down sights", gripads, was removed 24 Oct, author).
    // scopelearn: a short aim-down-sights press to read a gun's scope zoom (FarCry5Scope.cpp).
    // vehtriggers left: driving, LT (brake / reverse, throttle down, descend) comes from the left grip instead; a press that is also used
    // for a combo (right B, the menu button, the right stick as D-pad) stops braking until let go, and one held when the layout changes
    // waits until let go.
    bool left_grip_lt = false;
    {
        static std::atomic<bool> was_left{ false }, lgrip_wait{ false }, lgrip_combo{ false };
        if (veh_left != was_left.exchange(veh_left)) lgrip_wait = is_left_grip_button_down;
        if (!is_left_grip_button_down) lgrip_wait = false;
        const auto ra    = axis_of(right_joystick);
        const bool combo = is_right_b_button_down || system_button_down || (grip_dpad_right && (std::abs(ra.x) >= 0.5f || std::abs(ra.y) >= 0.5f));
        if (!is_left_grip_down) lgrip_combo = false;
        else if (combo) lgrip_combo = true;
        // dpadear: any free press away from the ear brakes (it is never a combo); a press at the ear is the modifier and never brakes.
        left_grip_lt = veh_left && is_left_grip_free && !(dpad_ear && left_at_ear) && !lgrip_wait.load() && !lgrip_combo.load() && !btn_layout;   // drivebuttons: X brakes instead
    }
    // menutabs (FarCry5Stereo.h; author 7 Nov 13:56): on the flat menu screen (the game's menus, the map, a load; not F12's flat play) the
    // triggers are the game's tabs, the left trigger LB and the right trigger RB (below), and the grips take the LT / RT the right trigger and the
    // right grip sent there: the left grip LT (the map zooms out, a menu's page to the left), the right grip RT (the map zooms in, the page to the
    // right). The left grip sends LT only once held 150 ms alone: a press used for a combo (+ menu: the map; + right B: RB; + a stick: the D-pad;
    // + left stick click: flat screen) sends no LT until let go, and one held as the menu screen comes up waits until let go.
    // menutabs off: as before (right trigger RT, right grip LT, left grip + right B RB). Left grip + right B stays RB either way.
    const bool menu_tabs = FarCry5Stereo::Get()->menu_tabs();
    bool       menu_lt   = false;
    {
        static std::atomic<bool> mt_was{ false }, mt_wait{ false }, mt_combo{ false };
        if (menu_tabs != mt_was.exchange(menu_tabs)) mt_wait = is_left_grip_button_down;
        if (!is_left_grip_button_down) mt_wait = false;
        const auto ra    = axis_of(right_joystick);
        const auto la    = axis_of(m_left_joystick);
        const bool combo = is_right_b_button_down || system_button_down || is_left_joystick_click_down ||
                           (grip_dpad_right && (std::abs(ra.x) >= 0.5f || std::abs(ra.y) >= 0.5f)) || (grip_dpad_left && (std::abs(la.x) >= 0.5f || std::abs(la.y) >= 0.5f));
        // dpadear: the grip's own press (is_left_grip_free), so away from the ear it is still LT here; only a press that is the modifier (at the
        // ear, or any with dpadear off) makes a combo. Before 9 Nov the left grip sent LT in menus only with the hand at the ear.
        if (!is_left_grip_free) mt_combo = false;
        else if (combo && is_left_grip_down) mt_combo = true;
        menu_lt = menu_tabs && is_left_grip_free && !mt_wait.load() && !mt_combo.load() && input_now - left_grip_pressed_at >= std::chrono::milliseconds(150);
    }
    const bool menu_rt       = menu_tabs && is_right_grip_down;
    bool       menu_rb       = false;   // menutabs: RB sent from the right trigger this poll (not a throw: note_rb below)
    const bool right_grip_lt = (lh ? is_left_grip_button_down : is_right_grip_down) && FarCry5Stereo::Get()->grip_sends_lt() && !veh_left && !btn_layout && !menu_tabs && !rope.active;   // grapplepad: LT climbs
    // mortarview (FarCry5Mounted.cpp): on a mortar on foot either grip held is the pad's aim button, the game's mortar view.
    const bool mortar_lt = FarCry5Stereo::Get()->mortar_view_grip() && (is_left_grip_raw || is_right_grip_raw);
    if (right_grip_lt || left_grip_lt || menu_lt || mortar_lt || FarCry5Stereo::Get()->debug_lt() || FarCry5Stereo::Get()->scope_probe_lt()) {
        pXinputGamepad->bLeftTrigger = 255;
    }
    if (fish.lt) pXinputGamepad->bLeftTrigger = 255;   // fishing: the reel
    FarCry5Stereo::Get()->note_lt(pXinputGamepad->bLeftTrigger > 128);
    FarCry5Stereo::Get()->note_grip(FarCry5Stereo::Get()->left_handed() ? is_left_grip_button_down : is_right_grip_down);

    // cargun (personal build v53, FarCry5HandActs.h): does this vehicle have guns of its own? Then the right trigger shoots them from the wheel too, LB is no
    // draw of the sidearm (it held the gas back while shooting) and the right grip draws none.
    static std::atomic<bool> s_cg_y{ false };
    bool cg_armed = false, cg_wheel = false;
    {
        static std::mutex         mx;
        static fc5::acts::CarGun  cg;
        std::scoped_lock          _{ mx };
        int      seat = -1, dseat = -1;
        uint64_t id   = 0;
        fc5::lua::vehicle_seat(seat, dseat, id);
        const bool on = fc5::acts::cargun_on() && !load_block && (btn_layout || veh_left) && (veh_type_now == 0 || veh_type_now == 1 || veh_type_now == 3);
        const auto o  = cg.step(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), on, id, is_right_trigger_down, drive.held[fc5::drive::kRight],
                                FarCry5Stereo::Get()->game_gun_out(), s_cg_y.exchange(false) || s_drive_keep.load());
        cg_armed = o.kind == fc5::acts::CarGun::kArmed;
        cg_wheel = o.kind != fc5::acts::CarGun::kPlain;
        if (o.learnt) {
            if (cg_armed) s_drive_draw_ms = 0;
            spdlog::warn("[Acts] cargun: vehicle {:x} {}", id, cg_armed ? "has guns of its own: the right trigger shoots them, the hand on the wheel or not" : "has none: the sidearm came");
        }
        if (o.put_away) fc5::lua::game_draw(0, true);
    }
    // Right trigger: RT (fire; the throttle while driving with vehtriggers right). Left trigger: LB (hold: the weapon wheel on foot; shoot from a vehicle).
    // vehtriggers left: driving, the two swap: the right trigger is the game's vehicle fire (LB: the sidearm drawn
    // and fired, or the vehicle's guns) and the left trigger the throttle (RT). A trigger held when the layout changes (getting in or out, a seat
    // change) sends nothing until it is let go: a held throttle does not open the weapon wheel, a held fire does not accelerate.
    {
        static std::atomic<bool> was_swapped{ false }, right_wait{ false }, left_wait{ false }, shot_was{ false }, rbrake_was{ false }, btn_was{ false }, menu_was{ false };
        static std::atomic<bool> foot_was{ false };
        const bool swapped = veh_left;
        if (swapped != was_swapped.exchange(swapped)) {
            right_wait = is_right_trigger_down;
            left_wait  = is_left_trigger_down;
            FarCry5Stereo::Get()->note_veh_triggers(swapped, is_right_trigger_down, is_left_trigger_down);
        }
        // drivebuttons: a trigger held when the button layout starts or ends (the vehicle's type known a moment after the seat) waits as well.
        if (btn_layout != btn_was.exchange(btn_layout)) {
            right_wait = right_wait.load() || is_right_trigger_down;
            left_wait  = left_wait.load() || is_left_trigger_down;
        }
        // drive: the right hand on the wheel or handlebars brakes with its trigger (LT) instead of shooting (LB). A right trigger held when the hand
        // takes or lets go of the wheel sends nothing until let go (no shot from a brake, no brake from a shot). drivebuttons: no brake from it.
        const bool rbrake = swapped && drive.right_brake && !btn_layout && !cg_armed;
        if (rbrake != rbrake_was.exchange(rbrake)) right_wait = right_wait.load() || is_right_trigger_down;
        // menutabs: a right trigger held as the menu screen comes up or goes sends nothing until let go (a held shot is no tab change, a press
        // held on a tab as play comes back is no shot).
        if (menu_tabs != menu_was.exchange(menu_tabs)) right_wait = right_wait.load() || is_right_trigger_down;
        // footbuttons: a left trigger held as the modifier when on foot ends (getting in, a menu) sends nothing until let go.
        if (foot_now != foot_was.exchange(foot_now)) left_wait = left_wait.load() || is_left_trigger_down;
        static std::atomic<bool> ts_was{ false };
        if (trig_swap != ts_was.exchange(trig_swap)) {   // grabhand: a trigger held as the hands change places sends nothing until let go
            right_wait = is_right_trigger_down;
            left_wait  = is_left_trigger_down;
        }
        if (!is_right_trigger_down) right_wait = false;
        if (!is_left_trigger_down) left_wait = false;
        const bool right = is_right_trigger_down && !right_wait.load(), left = is_left_trigger_down && !left_wait.load();
        // drivebuttons: whichever vehtriggers says, the right trigger shoots (LB) unless the right hand holds the gesture wheel or bars (then
        // nothing), and the left trigger sends nothing: neither accelerates nor brakes.
        const bool btn_shot = btn_layout && right && (!drive.held[fc5::drive::kRight] || cg_wheel);
        if (menu_tabs) {
            if (right) {   // menutabs: the tab to the right
                pXinputGamepad->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
                menu_rb = true;
            }
        } else if (!btn_layout && (swapped ? left : right)) {
            pXinputGamepad->bRightTrigger = 255;
        }
        if (menu_rt) pXinputGamepad->bRightTrigger = 255;   // menutabs: the right grip (the map zooms in)
        if (btn_layout) {
            if (btn_shot) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        } else if (rbrake && right) {
            pXinputGamepad->bLeftTrigger = 255;
        } else if (swapped ? right : (left && !foot_now && !fish_ltrig)) {   // footbuttons: on foot the left trigger is the D-pad modifier, left X the wheel; fishing: the reel
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        }
        const bool shot = (swapped && right && !rbrake && !btn_layout) || btn_shot;
        if (shot && !shot_was.exchange(true)) FarCry5Stereo::Get()->m_vt_shots++;
        if (!shot) shot_was = false;
        // vehdrivegun: when the right trigger last sent LB while driving (a weapon view soon after is the driver's sidearm).
        if (shot) FarCry5Stereo::Get()->m_vt_lb_t = std::chrono::steady_clock::now().time_since_epoch().count();
        FarCry5Stereo::Get()->m_vt_lb_held = shot;
        // fishing: the cast's flick holds RT (the fire gate lets the rod's RT through at once: FarCry5Stereo::motion_post_present).
        if (fish.rt) pXinputGamepad->bRightTrigger = 255;
    }
    {
        // fishing: the cast's, strike's and crank's buzzes; a firm one when a fish is on (the aim loop's fight).
        const int fl = lh ? fc5::gesture::kWeaponHand : fc5::gesture::kOtherHand, fr = lh ? fc5::gesture::kOtherHand : fc5::gesture::kWeaponHand;
        if (fish.buzz[fl] > 0.0f) trigger_haptic_vibration(0.0f, fish.buzz_s[fl], 1.0f, fish.buzz[fl], left_joystick);
        if (fish.buzz[fr] > 0.0f) trigger_haptic_vibration(0.0f, fish.buzz_s[fr], 1.0f, fish.buzz[fr], right_joystick);
    }


    // driveready (FarCry5Drive.h; author 7 Nov 08:54). The game's own pad
    // data (research\keybinding\input_mapping_db.fcb, the triggers vehicle layout) has one driver's input for the sidearm: LB, which draws it and
    // then fires. Its "change weapon" (Y) draws it without a shot (the author's 29 Oct 10:12 log). So, driving a car, quad, motorcycle or boat with
    // the right trigger as the shot (drivebuttons or vehtriggers left), a right grip the gesture drive does not take (away from the wheel or bars)
    // taps Y (driveready lb: LB, test) when no weapon is in the hands. The right trigger shoots (LB) as before. A grip at the wheel holds the wheel.
    // drivereadykeep (FarCry5Drive.h; author 14 Nov 07:41): on (default), a press that draws keeps the sidearm out after the grip is let go:
    // when the game puts it away (about 3 s after the last shot) Y is tapped again as soon as it is gone, until the right hand takes the wheel
    // or bars, the vehicle is left, or 3 taps in a row bring no weapon. Off: as before (taps again only while the grip stays held, every 2.5 s).
    {
        static std::atomic<bool>    rg_was{ false }, rd_wait{ false };
        static std::atomic<int64_t> tap_until{ 0 }, last_tap{ -100000 }, gone_since{ -1 };
        static std::atomic<int>     rd_said{ 0 }, keep_miss{ 0 };
        const int     rmode    = fc5::drive::ready_mode();
        const bool    ground   = veh_type_now == 0 || veh_type_now == 1 || veh_type_now == 3;
        const bool    ready_on = rmode != 0 && !load_block && ground && (btn_layout || veh_left) && !cg_armed;
        const bool    rg       = ready_on && is_right_grip_down;
        const int64_t now_ms   = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const bool    gun_out  = FarCry5Stereo::Get()->game_gun_out();
        // How long the hands have been empty (the weapon pass can miss a frame or two while the sidearm is out: a tap waits 200 ms).
        if (gun_out) gone_since = -1;
        else if (gone_since.load() < 0) gone_since = now_ms;
        const int64_t gone_ms  = gone_since.load() < 0 ? 0 : now_ms - gone_since.load();
        // drivereadykeep: ends when the right hand takes the wheel or bars, or the layout ends (getting out, a seat change, a menu).
        if (s_drive_keep.load() && (!ready_on || drive.held[fc5::drive::kRight] || !fc5::drive::ready_keep())) {
            s_drive_keep = false;
            keep_miss    = 0;
            // drivekeephold: with the game's put-away held off, the sidearm would stay in the hand on the wheel until the game's own time ran
            // out after the put-back: put away at once instead (the game's Holster, as the gameholster test).
            const bool put_away = ready_on && drive.held[fc5::drive::kRight] && fc5::dshold::holding() && gun_out;
            if (put_away) fc5::lua::game_draw(0, true);
            if (rd_said.fetch_add(1) < 60)
                spdlog::info("[Drive] drivereadykeep: the sidearm no longer kept out ({}){}", !ready_on ? "not driving a car, quad, bike or boat any more" : !fc5::drive::ready_keep() ? "drivereadykeep turned off" : "the right hand took the wheel or bars",
                             put_away ? ": the game's Holster asked (drivekeephold)" : "");
        }
        // carstow (FarCry5CarStow.h): the grip let go at the hip, or a quick tap of it, puts the sidearm away (the game's Holster, as above).
        {
            static std::mutex         cs_mx;
            static fc5::carstow::Stow cs;
            const int                 ri  = get_right_controller_index();
            float                     hip = 9.0f;
            if (ri > 0 && is_hmd_active()) {
                const glm::vec3 p{ get_transform(ri)[3] };
                hip = glm::length(p - glm::vec3{ fc5::gesture::hip_pose(get_transform(0), false)[3] });
                if (!std::isfinite(hip)) hip = 9.0f;
            }
            bool away = false;
            {
                std::lock_guard _{ cs_mx };
                away = cs.step(now_ms * 0.001, ready_on && !drive.held[fc5::drive::kRight], rg, gun_out, hip < 0.32f);
            }
            if (away) {
                s_drive_keep = false;
                keep_miss    = 0;
                rd_wait      = false;
                last_tap     = now_ms;
                fc5::lua::game_draw(0, true);
                trigger_haptic_vibration(0.0f, 0.08f, 1.0f, 0.5f, right_joystick);
                if (rd_said.fetch_add(1) < 120) spdlog::info("[Drive] carstow: the right grip let go {:.0f} cm from the hip: the sidearm put away (the game's Holster asked)", hip * 100.0f);
            }
        }
        // drivereadyaway (FarCry5Drive.cpp, patch 15; author 7 Nov 20:36): only a press
        // that starts away from the wheel or bars, and not just after letting go of them, draws; a press that starts nearer does nothing
        // until it is let go (grabbing at the wheel and missing it).
        static std::atomic<bool> rg_ok{ false };
        bool tap = false;
        if (rg) {
            const bool press = !rg_was.exchange(true);
            if (press) {
                const float d  = drive.dist[fc5::drive::kRight], since = drive.since_let_go[fc5::drive::kRight];
                const float aw = fc5::drive::ready_away();
                rg_ok          = d > aw && since > 1.0f;
                if (!rg_ok.load() && rd_said.fetch_add(1) < 60)
                    spdlog::info("[Drive] driveready: the right grip pressed {:.0f} cm from the wheel or bars{}: no draw (drivereadyaway {:.0f} cm, or within 1 s "
                                 "of letting go)", d * 100.0f, since < 1e2f ? fmt::format(", {:.1f} s after the right hand let go of them", since) : std::string{},
                                 aw * 100.0f);
                if (rg_ok.load() && fc5::drive::ready_keep() && !s_drive_keep.exchange(true)) {
                    keep_miss = 0;
                    if (rd_said.fetch_add(1) < 60)
                        spdlog::info("[Drive] drivereadykeep: the right grip pressed {:.0f} cm from the wheel or bars: the sidearm drawn and kept out until the right "
                                     "hand takes the wheel or bars", d * 100.0f);
                }
            }
            tap = rg_ok.load() && !gun_out && now_ms - last_tap.load() >= (press ? 400 : 2500);
        } else {
            rg_was = false;
        }
        // drivekeephold (FarCry5DsHold.cpp): the game's own put-away timer held off while the keep lasts; the first drive starts its one scan.
        if (ready_on && fc5::drive::ready_keep()) fc5::dshold::prepare();
        fc5::dshold::hold(s_drive_keep.load());
        // drivereadykeep: the game put the sidearm away: drawn again once the hands have been empty 200 ms and the last tap has had its answer.
        if (!tap && s_drive_keep.load() && !gun_out && gone_ms >= 200 && !rd_wait.load() && now_ms - last_tap.load() >= 400) tap = true;
        if (tap) {
            last_tap  = now_ms;
            tap_until = now_ms + 120;
            rd_wait   = true;
            if (rd_said.fetch_add(1) < 60)
                spdlog::info("[Drive] driveready: {}, no weapon in the hands: {} tapped ({})",
                             rg ? "the right grip held away from the wheel" : "the sidearm kept out (drivereadykeep) and gone from the hands", rmode == 2 ? "LB" : "Y",
                             rmode == 2 ? "the game's shoot, which draws the sidearm first" : "the game's change weapon, which draws the sidearm");
        }
        if (rd_wait.load() && gun_out) {
            rd_wait   = false;
            keep_miss = 0;
            if (rd_said.load() < 60) spdlog::info("[Drive] driveready: a weapon in the hands {} ms after the tap", now_ms - last_tap.load());
        } else if (rd_wait.load() && now_ms - last_tap.load() > 2500) {
            rd_wait = false;
            if (rd_said.load() < 60) spdlog::info("[Drive] driveready: no weapon in the hands 2.5 s after the tap");
            // drivereadykeep: no sidearm comes (none carried, or the game refuses in this seat): stop after 3 taps in a row rather than tap Y for ever.
            if (s_drive_keep.load() && keep_miss.fetch_add(1) + 1 >= 3) {
                s_drive_keep = false;
                keep_miss    = 0;
                spdlog::info("[Drive] drivereadykeep: 3 taps in a row brought no weapon: the sidearm no longer kept out");
            }
        }
        if (now_ms < tap_until.load()) pXinputGamepad->wButtons |= rmode == 2 ? XINPUT_GAMEPAD_LEFT_SHOULDER : XINPUT_GAMEPAD_Y;

    }

    // Left grip (the modifier) + right B: RB (throw), without resting a thumb on the thumbrest. footbuttons: on foot the left trigger held +
    // right B too (lt_b above), also with the weapon wheel open (left X held).
    {
        const bool rb_grip = is_left_grip_down && is_right_b_button_down;
        const bool rb_now  = rb_grip || lt_b;   // lt_b: right B is down
        if (rb_now) {
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
            pXinputGamepad->wButtons &= ~XINPUT_GAMEPAD_Y;
            fc5::reload::b_heal_throw();   // bheal: no Y from this press once let go either
        }
        static std::atomic<bool> rb_was{ false };
        static std::atomic<int>  rb_said{ 0 };
        if (rb_now != rb_was.exchange(rb_now) && rb_now && rb_said.fetch_add(1) < 40)
            spdlog::info("[Pad] RB (throw) from right B with the {} held (weapon wheel {})", rb_grip ? "left grip, the modifier," : "left trigger (footbuttons)",
                         FarCry5Stereo::Get()->wheel_open() ? "open" : "closed");
    }

    // Thumbrest touches are no buttons (author 16 Oct: a resting thumb threw or opened the wheel).

    const auto is_dpad_up_down = is_action_active_any_joystick(m_action_dpad_up);

    if (is_dpad_up_down) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_UP;
    }

    const auto is_dpad_right_down = is_action_active_any_joystick(m_action_dpad_right);

    if (is_dpad_right_down) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
    }

    const auto is_dpad_down_down = is_action_active_any_joystick(m_action_dpad_down);

    if (is_dpad_down_down) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_DOWN;
    }

    const auto is_dpad_left_down = is_action_active_any_joystick(m_action_dpad_left);

    if (is_dpad_left_down) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
    }

    const auto left_joystick_axis = axis_of(left_joystick);
    const auto right_joystick_axis = axis_of(right_joystick);

    const auto true_left_joystick_axis = axis_of(m_left_joystick);
    const auto true_right_joystick_axis = axis_of(m_right_joystick);

    pXinputGamepad->sThumbLX = (int16_t)std::clamp<float>(((float)pXinputGamepad->sThumbLX + left_joystick_axis.x * 32767.0f), -32767.0f, 32767.0f);
    pXinputGamepad->sThumbLY = (int16_t)std::clamp<float>(((float)pXinputGamepad->sThumbLY + left_joystick_axis.y * 32767.0f), -32767.0f, 32767.0f);

    pXinputGamepad->sThumbRX = (int16_t)std::clamp<float>(((float)pXinputGamepad->sThumbRX + right_joystick_axis.x * 32767.0f), -32767.0f, 32767.0f);
    pXinputGamepad->sThumbRY = (int16_t)std::clamp<float>(((float)pXinputGamepad->sThumbRY + right_joystick_axis.y * 32767.0f), -32767.0f, 32767.0f);


    // scopegrab: the weapon hand's stick (left-handed: the left one) zooms while the other hand holds the scope, once it has been at its centre since
    // the grab; its up / down then neither walks nor turns.
    static std::atomic<bool> zoom_ready{ false };
    const auto               zoom_axis = scope_grab && lh ? left_joystick_axis : right_joystick_axis;
    if (!scope_grab) zoom_ready = false;
    else if (std::abs(zoom_axis.x) < 0.3f && std::abs(zoom_axis.y) < 0.3f) zoom_ready = true;
    const bool zoom_push = scope_grab && zoom_ready.load() && std::abs(zoom_axis.y) > std::abs(zoom_axis.x);
    if (zoom_push && lh) pXinputGamepad->sThumbLX = pXinputGamepad->sThumbLY = 0;
    if (zoom_push && !lh) pXinputGamepad->sThumbRX = 0;

    // Touching the thumbrest allows us to use the thumbstick as a dpad.  Additional options are for controllers without capacitives/games that rely solely on DPad
    // (The left grip held as the modifier; footbuttons: or the left trigger held on foot.)
    if (dpad_mod) {

        float ty{0.0f};
        float tx{0.0f};
        //SHORT ThumbY{0};
        //SHORT ThumbX{0};
        // If someone is accidentally touching both thumbrests while also moving a joystick, this will default to left joystick.

        // grip_dpad_left / grip_dpad_right: that stick was centred since the grip became the modifier (above).
        const bool left_dpad  = grip_dpad_left;
        const bool right_dpad = grip_dpad_right;
        if (left_dpad) {
            ty = true_left_joystick_axis.y; // ? wants_swap
            tx = true_left_joystick_axis.x;
        }

        if (ty >= 0.5f) {
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_UP;
        }

        if (ty <= -0.5f) {
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_DOWN;
        }

        if (tx >= 0.5f) {
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
        }

        if (tx <= -0.5f) {
            pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
        }

        // The other stick is the D-pad too while the grip is held, so the left stick can keep walking:
        // grip + right stick = D-pad (the right stick neither turns nor looks meanwhile).
        const auto other = right_joystick_axis;
        if (right_dpad && (std::abs(other.x) >= 0.5f || std::abs(other.y) >= 0.5f)) {
            if (other.y >= 0.5f) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_UP;
            if (other.y <= -0.5f) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_DOWN;
            if (other.x >= 0.5f) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_RIGHT;
            if (other.x <= -0.5f) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_DPAD_LEFT;
        }
        if (right_dpad) {   // the right stick is the D-pad: it does not turn meanwhile
            pXinputGamepad->sThumbRX = 0;
            pXinputGamepad->sThumbRY = 0;
        }
        if (std::abs(tx) >= 0.5f || std::abs(ty) >= 0.5f) {
            // The left stick used as the D-pad (as before): it does not walk meanwhile.
            pXinputGamepad->sThumbLY = 0;
            pXinputGamepad->sThumbLX = 0;
        }
    }


    // walkbasis (FarCry5Walk.cpp): the left stick turned so forward is where the head looks, also with a weapon in hand.
    if (load_block) {
        // loadpopup: nothing of the player's (the gesture's own presses next), except walking and turning (loadmove; author 16 Nov 15:02; his 15:00:47 popup came right after the crash cutscene and he
        // was knocked down 5 s into it): the left stick, its click (sprint) and the right stick's X (the snap or smooth turn). The buttons, triggers
        // and grips stay held back, and the right stick's up / down (stickjump's jump and crouch) too.
        const SHORT lx = pXinputGamepad->sThumbLX, ly = pXinputGamepad->sThumbLY, rx = pXinputGamepad->sThumbRX;
        const WORD  l3 = pXinputGamepad->wButtons & XINPUT_GAMEPAD_LEFT_THUMB;
        std::memset(pXinputGamepad, 0, sizeof(*pXinputGamepad));
        pXinputGamepad->sThumbLX = lx;
        pXinputGamepad->sThumbLY = ly;
        pXinputGamepad->sThumbRX = rx;
        pXinputGamepad->wButtons = l3;
    }
    FarCry5Stereo::Get()->walk_left_stick(pXinputGamepad->sThumbLX, pXinputGamepad->sThumbLY);
    // roomscale (FarCry5RoomScale.cpp): the push that walks the body under the headset, added to a left stick the player has let go.
    const SHORT rs_x = pXinputGamepad->sThumbLX, rs_y = pXinputGamepad->sThumbLY;
    fc5::roomscale::left_stick(pXinputGamepad->sThumbLX, pXinputGamepad->sThumbLY, load_block);
    if (fc5::ladder::on() && fc5::ladder::on_ladder()) {   // ladderclimb: no push of roomscale's on a ladder (it would climb); the hands' climb
        pXinputGamepad->sThumbLX = ladder.push ? (SHORT)0 : rs_x;
        pXinputGamepad->sThumbLY = ladder.push ? (SHORT)std::lround(std::clamp(ladder.stick, -1.0f, 1.0f) * 32767.0f) : rs_y;
    }
    if (rope.active) {
        // grapplepad: the rope's swing is the game's left stick Y: the stick as held (no walk basis turn, no roomscale push).
        pXinputGamepad->sThumbLX = (int16_t)std::clamp(left_joystick_axis.x * 32767.0f, -32767.0f, 32767.0f);
        pXinputGamepad->sThumbLY = (int16_t)std::clamp(left_joystick_axis.y * 32767.0f, -32767.0f, 32767.0f);
        if (std::abs(left_joystick_axis.y) < 0.2f && rope_swing != 0.0f) pXinputGamepad->sThumbLY = (int16_t)(std::clamp(rope_swing, -1.0f, 1.0f) * 32767.0f);   // ropeswing
    }
    // drive: the wheel's or handlebars' turn is the left stick's X, the stick's move the left stick (added to the thumbstick's).
    fc5::drive::note_thumb(pXinputGamepad->sThumbLX / 32767.0f);   // personal build: before the wheel's own steering is added
    if (!load_block && (drive.steer_on || drive.stick_on)) {
        const float dx = drive.steer_on ? drive.steer : drive.sx, dy = drive.stick_on ? drive.sy : 0.0f;
        pXinputGamepad->sThumbLX = (int16_t)std::clamp((float)pXinputGamepad->sThumbLX + dx * 32767.0f, -32767.0f, 32767.0f);
        pXinputGamepad->sThumbLY = (int16_t)std::clamp((float)pXinputGamepad->sThumbLY + dy * 32767.0f, -32767.0f, 32767.0f);
    }
    if (!load_block && vault_ahead && std::hypot(left_joystick_axis.x, left_joystick_axis.y) < 0.3f) {   // vaulthands: toward it
        pXinputGamepad->sThumbLX = 0;
        pXinputGamepad->sThumbLY = 32767;
    }
    if (!load_block && suit_fly) {   // suitarms
        pXinputGamepad->sThumbLX = (int16_t)(std::clamp(suit_x, -1.0f, 1.0f) * 32767.0f);
        pXinputGamepad->sThumbLY = (int16_t)(std::clamp(suit_y, -1.0f, 1.0f) * 32767.0f);
    }
    if (!load_block && (chute_x != 0.0f || chute_y != 0.0f)) {   // chutehands
        pXinputGamepad->sThumbLX = (int16_t)std::clamp((float)pXinputGamepad->sThumbLX + chute_x * 32767.0f, -32767.0f, 32767.0f);
        pXinputGamepad->sThumbLY = (int16_t)std::clamp((float)pXinputGamepad->sThumbLY + chute_y * 32767.0f, -32767.0f, 32767.0f);
    }
    {
        // steerstep (FarCry5SteerTune.cpp, test): a timed left stick X and RT over the controllers'; steerprobe: what the game's poll gets.
        float sx = 0.0f;
        int   srt = 0;
        if (fc5::steertune::step_value(sx, srt)) {
            pXinputGamepad->sThumbLX      = (int16_t)std::clamp(sx * 32767.0f, -32767.0f, 32767.0f);
            pXinputGamepad->bRightTrigger = (BYTE)std::max<int>(pXinputGamepad->bRightTrigger, srt);
        }
        if (!from_pad) fc5::steertune::note_poll(pXinputGamepad->sThumbLX / 32767.0f);
    }

    {
        // rockhand (FarCry5Gesture.h): the player's rock press goes to the mod, whole (from its start until it is let go).
        static std::atomic<bool> down_was{ false }, mine{ false };
        const bool down = (pXinputGamepad->wButtons & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
        bool       edge = false;
        if (!down) down_was = mine = false;
        else if (!down_was.exchange(true)) mine = edge = fc5::gesture::rock_catch();
        if (mine.load()) pXinputGamepad->wButtons &= ~XINPUT_GAMEPAD_DPAD_DOWN;
        fc5::gesture::rock_button(edge, !down && std::abs(right_joystick_axis.y) < 0.3f);
        if (edge) spdlog::info("[Pad] the rock button (left grip modifier {}, left trigger modifier {}): not sent to the game", is_left_grip_down, lt_mod);
    }
    pXinputGamepad->wButtons |= gesture.buttons;
    if (vault_a && !load_block) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_A;   // vaulthands: the game's own vault
    if (!load_block) pXinputGamepad->wButtons |= (acts_a ? XINPUT_GAMEPAD_A : 0) | (acts_b ? XINPUT_GAMEPAD_B : 0) | (acts_y ? XINPUT_GAMEPAD_Y : 0) | acts2_btn;   // handacts
    if (!load_block && acts2_torch) pXinputGamepad->bRightTrigger = 255;   // torchhands (before the fire gate, as the trigger itself)
    bool rope_keep = false;
    {   // hookthrow (FarCry5HookThrow.h): the grappling hook thrown by hand at a marker the game shows: its grapple button (pad X)
        const auto&            st = FarCry5Stereo::Get();
        fc5::hookthrow::Hands  hk{};
        hk.allowed = st->motion_enabled() && !st->flat_screen_on() && !st->in_any_vehicle() && !load_block && is_hmd_active() && !fc5::ladder::on_ladder() && !gesture.wheel && !mounted_grips;
        hk.caught  = rope.active || fc5::lua::player_state(107);
        hk.air     = !hk.caught && fc5::lua::player_state(91);   // in the air (the [State] logs)
        {
            const auto rv = fc5::ladder::rope_view();
            hk.anchor     = { rv.hook[0], rv.hook[1], rv.hook[2] };
            hk.anchor_ok  = rv.on && rv.hook_ok;
            hk.holds      = rv.on && (rv.hold[0] || rv.hold[1]);
        }
        const bool idle   = fc5::gesture::throw_phase() == fc5::gesture::ThrowPhase::Idle && !fc5::gesture::rock_shown();
        const bool gun    = st->game_gun_out() && !gesture.slung;
        const bool busy   = st->two_hand_held() || st->scope_grabbed() || fc5::reload::mag_in_left_hand();   // the other hand's
        const int  hki[2]{ get_right_controller_index(), get_left_controller_index() };
        const bool raw[2]{ is_right_grip_raw, is_left_grip_raw };
        for (int h = 0; h < 2; ++h) {
            const int role = h ? left_role : right_role;
            hk.claim[h] = hook_claim[h];
            hk.grip[h] = raw[h] || hook_claim[h];
            hk.free[h] = hook_claim[h] || idle && !gesture.grip_taken[role] && !(role == fc5::gesture::kWeaponHand ? gun : busy);
            if (hki[h] <= 0) continue;
            const glm::mat4 m = get_transform(hki[h]);
            hk.tracked[h]     = std::isfinite(m[3][0] + m[3][1] + m[3][2]) && (m[0][0] != 0.0f || m[1][1] != 0.0f || m[2][2] != 0.0f);
            hk.pos[h]         = glm::vec3{ m[3] };
        }
        if (is_hmd_active()) hk.look = -glm::vec3{ get_transform(0)[2] };
        const auto ho = fc5::hookthrow::poll(hk);
        if (ho.press) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_X;
        if (ho.keep) rope_keep = true;
        for (int h = 0; h < 2; ++h)
            if (ho.tick == h && !ho.ready[h] && !ho.thrown[h]) trigger_haptic_vibration(0.0f, 0.03f, 1.0f, 0.18f, h ? left_joystick : right_joystick);   // hookrope: each time round
            else if (ho.ready[h] || ho.thrown[h]) trigger_haptic_vibration(0.0f, ho.thrown[h] ? 0.10f : 0.05f, 1.0f, ho.thrown[h] ? 0.8f : 0.35f, h ? left_joystick : right_joystick);
    }
    {
        // Each D-pad press sent to the game, with what made it (the left grip as modifier, trigger touch, a gesture).
        static WORD dpad_was = 0;
        const WORD  dpad     = pXinputGamepad->wButtons & (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT);
        if (dpad != dpad_was) {
            spdlog::info("[Pad] D-pad {:x} (was {:x}): left grip modifier {}, left trigger modifier {} (dpadear {}, at the ear {}, two-handed hold {}, near the weapon {}, grip decided {}), gesture {:x}; sticks L ({:.2f},{:.2f}) R ({:.2f},{:.2f})",
                         dpad, dpad_was, is_left_grip_down, lt_mod, dpad_ear, left_at_ear, FarCry5Stereo::Get()->two_hand_held(), grip_near_weapon, FarCry5Stereo::Get()->other_grip_decided(),
                         gesture.buttons & 0xF, true_left_joystick_axis.x, true_left_joystick_axis.y, right_joystick_axis.x, right_joystick_axis.y);
            dpad_was = dpad;
        }
    }
    FarCry5Stereo::Get()->note_rb((pXinputGamepad->wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0 && !menu_rb);   // menutabs: a tab change is no throw
    {   // vehstay (v60): X held is also the game's way out of a vehicle. After getting in it is kept from the game for 5 s, and as long as it has not been let go since.
        static std::mutex mx;
        static double     in_t = -1.0;
        static bool       held = false, x_was = false, told = false;
        static int        said = 0;
        std::scoped_lock  _{ mx };
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        int          drv = -1, type = -1;
        const int    vs  = fc5::lua::vehicle_state(drv, type);
        const bool   in  = fc5::lua::player_state(22) && type != 2 && type != 6;   // (not the parachute or the wingsuit)
        const bool   x   = (pXinputGamepad->wButtons & XINPUT_GAMEPAD_X) != 0;
        if (in && in_t < 0.0) {
            in_t = t; held = x; told = false;
            if (said++ < 300) spdlog::warn("[VehStay] getting in: X {}", x ? "still held" : "not held");
        } else if (!in && in_t >= 0.0) {
            if (said++ < 300) spdlog::warn("[VehStay] out after {:.1f} s: X {} then; states{}", t - in_t, x_was ? "pressed" : "not pressed", fc5::acts2::states());
            in_t = -1.0;
        }
        if (!x) held = false;
        if (in && x != x_was && said++ < 300)
            spdlog::warn("[VehStay] X {} {:.1f} s after getting in (vehicle {}, type {}, driver {}); left upper button {}, by a gesture {}", x ? "pressed" : "let go", t - in_t, vs, type, drv, is_left_b_button_down, (acts2_btn & XINPUT_GAMEPAD_X) != 0);
        x_was = x;
        if (in && x && (held || t - in_t < 5.0)) {
            pXinputGamepad->wButtons &= ~XINPUT_GAMEPAD_X;
            if (!told && said++ < 300) spdlog::warn("[VehStay] X kept from the game: just got in");
            told = true;
        }
    }
    FarCry5Stereo::Get()->note_pad_buttons(pXinputGamepad->wButtons);   // gunstill: reload (X), sprint (left stick press)
    // mapsticky: the presses that close the map (B, Back) or open the pause menu (Start) end its hold on the flat screen.
    FarCry5Stereo::Get()->note_map_close((pXinputGamepad->wButtons & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) != 0);
    // binoczoom: D-pad up is the game's binocular toggle on foot.
    FarCry5Stereo::Get()->note_binoc_press((pXinputGamepad->wButtons & XINPUT_GAMEPAD_DPAD_UP) != 0);

    // Motion controls: the right stick turns the mod's body frame instead of the game camera, which
    // follows the gun.
    // On the flat screen (menus, the world map) the controllers are a plain pad: sticks pan and zoom,
    // the trigger selects.
    // Driving: the throttle (RT, from the right or the left trigger, vehtriggers) is never held back for the aim.
    const bool in_vehicle = FarCry5Stereo::Get()->in_vehicle();
    // manualbow (FarCry5Bow.cpp): the string drawn by hand holds the game's fire, so its bow draws; the grip let go releases it (the shot).
    if (gesture.bow_rt) pXinputGamepad->bRightTrigger = 255;
    // Sling: a weapon hanging on the sling does not fire.
    if (gesture.slung) pXinputGamepad->bRightTrigger = 0;
    // Throwable: from the grab to the end of the throw the right trigger does not fire (the game is throwing). reloadmanual: nor with the
    // magazine out, the handle to rack or the game's reload not done (FarCry5Reload.cpp).
    if (gesture.no_fire) pXinputGamepad->bRightTrigger = 0;
    // The ammo ledger's one-shot hold (FarCry5Reload.cpp): its last real round has left, held at once, before the next clip read.
    if (fc5::reload::ledger_shot_hold()) pXinputGamepad->bRightTrigger = 0;
    const bool motion_view = FarCry5Stereo::Get()->motion_enabled() && !FarCry5Stereo::Get()->flat_screen_on();
    if (float wx = 0.0f, wy = 0.0f; FarCry5Stereo::Get()->wheel_test(wx, wy)) {
        pXinputGamepad->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
        pXinputGamepad->sThumbRX = (int16_t)(wx * 32767.0f);
        pXinputGamepad->sThumbRY = (int16_t)(wy * 32767.0f);
    }
    // sidearm (sidearmpick wheel, FarCry5Gesture): the hip's pick of the wheel's rightmost slot, LB held with the right stick to the right.
    if (gesture.wheel) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    // Weapon wheel (wheelstick): LB held on foot opens it; the game picks the slot from the right stick.
    FarCry5Stereo::Get()->note_wheel(motion_view && !in_vehicle && (pXinputGamepad->wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0);
    // stickjump (FarCry5FootPad.h; author 11 Nov): on foot the right stick up is A (jump), down
    // B (crouch / slide). Not in any vehicle seat, the weapon wheel (open, or LB sent this poll: opening it, the sidearm pick), a stick as the D-pad
    // (left grip or left trigger), the scope zoom (scopezoomstick), a tutorial pop-up, the flat screen or a load. A jump or crouch push does not turn.
    {
        const auto st      = FarCry5Stereo::Get();
        const bool lb_now  = (pXinputGamepad->wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
        const bool allowed = motion_view && !load_block && !in_vehicle && !st->in_any_vehicle() && !st->wheel_open() && !lb_now && !gesture.wheel && !dpad_mod && !st->mortar_view_now() &&
                             !st->scope_stick_owned() && !st->popup_esc_now() && !rope.active;   // grapplepad: the stick climbs on the rope
        const auto sj = fc5::footpad::stick_poll(right_joystick_axis.x, right_joystick_axis.y, allowed);
        if (sj.a) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_A;
        if (sj.b) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_B;
        s_stick_b = sj.b;   // handacts: the player's own crouch
        if (sj.turn_block) pXinputGamepad->sThumbRX = 0;
    }
    if (motion_view && FarCry5Stereo::Get()->wheel_open()) {
        FarCry5Stereo::Get()->set_trigger(false);
        pXinputGamepad->bRightTrigger = 0;
        FarCry5Stereo::Get()->set_turn_input(0.0f);
    } else if (motion_view) {
        // Fire waits for the game camera to reach the barrel line (see FarCry5Stereo::motion_post_present).
        // grapplepad: on the rope the right trigger climbs (set below): no turn of the game's aim onto the barrel, no fire gate.
        bool trig_now = !in_vehicle && !rope.active && pXinputGamepad->bRightTrigger > 128;
        {   // v43: a tap let go before the aim was there still fires
            static std::mutex        tap_mx;
            static fc5::shotaim::Tap tap;
            static bool              tap_was = false;
            std::scoped_lock         _{ tap_mx };
            const bool blocked = in_vehicle || rope.active || gesture.slung || gesture.no_fire || gesture.bow_rt || load_block || fc5::reload::ledger_shot_hold();
            trig_now = tap.step(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), trig_now, is_right_trigger_down, blocked, FarCry5Stereo::Get()->fire_open());
            if (tap.kept && !tap.fired && !tap_was) spdlog::info("[Motion] quick tap: the trigger let go before the aim was there, the shot is kept");
            tap_was = tap.kept;
        }
        FarCry5Stereo::Get()->set_trigger(trig_now);
        if (!in_vehicle && !rope.active) pXinputGamepad->bRightTrigger = FarCry5Stereo::Get()->fire_open() ? 255 : 0;
        FarCry5Stereo::Get()->set_turn_input(FarCry5Stereo::Get()->mortar_view_now() ? 0.0f : float(pXinputGamepad->sThumbRX) / 32767.0f);   // mortarview: no turn
        // vehstick: piloting with head look the mouse no longer turns the aircraft: the right stick does (left / right only).
        bool veh_stick = FarCry5Stereo::Get()->vehicle_stick_pass();
        // stickview: in a vehicle the right stick reaches the game only in a helicopter or a plane (vehscript's type; unknown: flying).
        bool veh_air = true;
        if (in_vehicle && FarCry5Stereo::Get()->stick_view()) {
            int drv = -1, type = -1;
            veh_air = (fc5::lua::vehicle_state(drv, type) == 1 && type >= 0) ? (type == 4 || type == 5) : FarCry5Stereo::Get()->veh_flying();
            veh_stick = veh_stick && veh_air;
        }
        // scopezoomstick: on foot the right stick's up / down is not sent to the game; it zooms a scope held with two hands.
        // The stick as the D-pad does not zoom (left trigger + stick up opened the binoculars and zoomed at once).
        const bool zoom_off = in_vehicle || (scope_grab ? !zoom_ready.load() : dpad_mod);
        FarCry5Stereo::Get()->note_zoom_stick(zoom_off ? 0.0f : zoom_axis.x, zoom_off ? 0.0f : zoom_axis.y);
        if (plane_quiet) veh_stick = false;   // driveplanestick off: nothing from the right stick in a plane
        if (!veh_stick) pXinputGamepad->sThumbRX = 0;
        // helipitch: piloting a helicopter the right stick's up / down goes to the game as its own right stick Y (its look / pitch),
        // pushed forward = nose down, past a 0.25 dead zone so a turn's sideways push does not pitch. A known other vehicle type
        // (vehscript) never gets it.
        const float ry         = float(pXinputGamepad->sThumbRY) / 32767.0f;   // 0 while the left grip makes it the D-pad
        bool        heli_pitch = FarCry5Stereo::Get()->heli_pitch_pass() && veh_air;
        if (heli_pitch) {
            int drv = -1, type = -1;
            if (fc5::lua::vehicle_state(drv, type) == 1 && type >= 0 && type != 4) heli_pitch = false;
        }
        {
            static bool pitch_was = false;
            if (heli_pitch != pitch_was) {
                spdlog::info("[Pad] helipitch: the right stick's up / down {}", heli_pitch ? "goes to the game (pushed forward = nose down)" : "not sent (not piloting a helicopter, or off)");
                pitch_was = heli_pitch;
            }
        }
        // stickspeed (default on, saved; F11 Layout > Vehicles): driving a car, a quad, a motorcycle or a boat, the right stick's up is the
        // throttle (RT) and down the brake / reverse (LT), past a 0.2 dead zone, the further the more; the triggers still work (the larger wins).
        // ry is 0 while the left grip makes the right stick the D-pad.
        {
            int        drv = -1, type = -1;
            const int  vs        = in_vehicle ? fc5::lua::vehicle_state(drv, type) : -1;
            const bool speed     = in_vehicle && !btn_layout && FarCry5Stereo::Get()->stick_speed_pass(vs == 1 ? type : -1);   // drivebuttons: A and X instead
            static bool speed_was = false;
            if (speed != speed_was) {
                spdlog::info("[Pad] stickspeed: the right stick's up / down {} (vehicle type {})", speed ? "is the throttle / brake" : "not the throttle / brake", vs == 1 ? type : -1);
                speed_was = speed;
            }
            if (speed && std::abs(ry) > 0.2f) {
                const BYTE v = (BYTE)std::clamp((std::abs(ry) - 0.2f) / 0.8f * 255.0f, 0.0f, 255.0f);
                if (ry > 0.0f) pXinputGamepad->bRightTrigger = std::max(pXinputGamepad->bRightTrigger, v);
                else pXinputGamepad->bLeftTrigger = std::max(pXinputGamepad->bLeftTrigger, v);
            }
        }
        pXinputGamepad->sThumbRY = 0;
        if (heli_pitch && std::abs(ry) > 0.25f) {
            const float p            = std::copysign((std::abs(ry) - 0.25f) / 0.75f, ry);
            pXinputGamepad->sThumbRY = (int16_t)std::clamp(-p * 32767.0f, -32767.0f, 32767.0f);
        }
        // driveheli (FarCry5Drive.h; author 7 Nov 10:59): piloting a helicopter, the right stick's turn (X) and pitch (helipitch's Y) shaped, scaled down and smoothed.
        {
            int        hdrv = -1, htype = -1;
            const bool heli_now = in_vehicle && fc5::lua::vehicle_state(hdrv, htype) == 1 && htype == 4;
            float      hx = float(pXinputGamepad->sThumbRX) / 32767.0f, hy = float(pXinputGamepad->sThumbRY) / 32767.0f;
            fc5::drive::heli_stick(heli_now, hx, hy, heli_pitch);
            if (heli_now) {
                pXinputGamepad->sThumbRX = (int16_t)std::lround(std::clamp(hx, -1.0f, 1.0f) * 32767.0f);
                pXinputGamepad->sThumbRY = (int16_t)std::lround(std::clamp(hy, -1.0f, 1.0f) * 32767.0f);
            }
        }
        // stickview: the game's camera turned by the stick is not the aircraft's attitude (planelook does not learn its seat meanwhile).
        if (in_vehicle && (std::abs(pXinputGamepad->sThumbRX) > 3000 || pXinputGamepad->sThumbRY != 0)) FarCry5Stereo::Get()->note_veh_rstick();
        if (FarCry5Stereo::Get()->stick_aim() || FarCry5Stereo::Get()->fish_stick_on()) {
            // The game camera is steered onto the barrel / head direction through the right stick. fishing (the fight): the rod moved against
            // the fish from where the real rod points.
            pXinputGamepad->sThumbRX = (int16_t)std::clamp(FarCry5Stereo::Get()->stick_x() * 32767.0f, -32767.0f, 32767.0f);
            pXinputGamepad->sThumbRY = (int16_t)std::clamp(FarCry5Stereo::Get()->stick_y() * 32767.0f, -32767.0f, 32767.0f);
        }
        if (FarCry5Stereo::Get()->mortar_view_now()) {
            // mortarview: the right stick is the game's own in the mortar view (its target), as on a pad.
            pXinputGamepad->sThumbRX = (int16_t)std::clamp(right_joystick_axis.x * 32767.0f, -32767.0f, 32767.0f);
            pXinputGamepad->sThumbRY = (int16_t)std::clamp(right_joystick_axis.y * 32767.0f, -32767.0f, 32767.0f);
        }
    }
    // drive, stick (helicopter, plane): the hand turned about the vertical on the stick is the right stick's X (after the branches above, which zero it).
    if (!load_block && drive.twist_on && drive.twist != 0.0f && !plane_quiet) {   // driveplanestick off: not in a plane either
        pXinputGamepad->sThumbRX = (int16_t)std::clamp(drive.twist * 32767.0f, -32767.0f, 32767.0f);
        FarCry5Stereo::Get()->note_veh_rstick();
    }
    if (gesture.wheel) {   // the sidearm slot's pick: the stick set whatever the wheel setting (after the branches above, which zero it)
        pXinputGamepad->sThumbRX     = (int16_t)std::clamp(gesture.wheel_x * 32767.0f, -32767.0f, 32767.0f);
        pXinputGamepad->sThumbRY     = (int16_t)std::clamp(gesture.wheel_y * 32767.0f, -32767.0f, 32767.0f);
        pXinputGamepad->bRightTrigger = 0;
    }
    {   // wheelhand (v62, FarCry5HandActs2.h): the left hand's move from where it was as the wheel opened is the right stick, unless that is pushed
        static std::mutex              wm;
        static fc5::acts2::WheelHand   wheel_hand;
        static int                     wh_said = 0;
        std::scoped_lock               _{ wm };
        const bool open = motion_view && FarCry5Stereo::Get()->wheel_open() && !gesture.wheel && fc5::acts2::wheel_hand_on() && is_hmd_active();
        bool       ok   = false;
        fc5::acts::V3 p{}, r{ 1.0f, 0.0f, 0.0f }, u{ 0.0f, 1.0f, 0.0f };
        if (open) {
            const glm::mat4 hm = get_transform(0), lm = get_transform(get_left_controller_index());
            const glm::vec3 d  = glm::vec3{ lm[3] } - glm::vec3{ hm[3] };
            ok = std::isfinite(d.x + d.y + d.z) && glm::length(glm::vec3{ lm[3] }) > 1e-4f;
            p  = { d.x, d.y, d.z };
            r  = { hm[0][0], hm[0][1], hm[0][2] };
            u  = { hm[1][0], hm[1][1], hm[1][2] };
        }
        const auto wh = wheel_hand.step(open, ok, p, r, u);
        if (wh.on && std::hypot(right_joystick_axis.x, right_joystick_axis.y) < 0.3f) {
            pXinputGamepad->sThumbRX = (int16_t)std::clamp(wh.x * 32767.0f, -32767.0f, 32767.0f);
            pXinputGamepad->sThumbRY = (int16_t)std::clamp(wh.y * 32767.0f, -32767.0f, 32767.0f);
            if (wh.tick) {
                trigger_haptic_vibration(0.0f, 0.03f, 1.0f, 0.4f, get_left_joystick());
                if (wh_said++ < 200) spdlog::warn("[Wheel] the left hand picks eighth {} (0 up, 2 right): stick ({:+.2f}, {:+.2f})", wheel_hand.slot, wh.x, wh.y);
            }
        }
    }
    // wheelmouse (FarCry5Stereo::wheel_mouse_tick): the stick the open wheel gets, also pushed through the mouse for the game's keyboard wheel.
    if (motion_view && FarCry5Stereo::Get()->wheel_open())
        FarCry5Stereo::Get()->note_wheel_stick(float(pXinputGamepad->sThumbRX) / 32767.0f, float(pXinputGamepad->sThumbRY) / 32767.0f);
    // meleehit (FarCry5Melee.cpp): a hit presses the game's melee (after the fire gate, which would hold RT back) and pulses the weapon hand.
    {
        float melee_buzz = 0.0f;
        const WORD btn_own = pXinputGamepad->wButtons;
        const BYTE rt_own  = pXinputGamepad->bRightTrigger;
        FarCry5Stereo::Get()->melee_pad(pXinputGamepad->wButtons, pXinputGamepad->bRightTrigger, melee_buzz);
        if (gesture.melee_hold && lt_mod) {   // meleethrowbutton (v56): aimed to throw (LT): a swing's own press would throw it before it is let go
            fc5::heavy::note_throw();
            pXinputGamepad->wButtons      = btn_own;
            pXinputGamepad->bRightTrigger = rt_own;
        }
        if (melee_buzz > 0.0f) trigger_haptic_vibration(0.0f, 0.06f, 1.0f, melee_buzz, lh ? left_joystick : right_joystick);
    }
    // drivebuttons: the throttle and brake from A and X (after the sling and throw gates above, which would hold RT back).
    // drivegunthrottle (FarCry5Drive.cpp, patch 15; author 7 Nov 20:36): with the sidearm
    // out, RT is the game's drive-and-shoot trigger, so right A sends none then, nor just after a Y or LB, nor for 1.5 s after the sidearm goes
    // away (the game drew it again on RT 1.1 s after putting it away, 14:00:57). drivegunthrottle stick (test): the left stick instead.
    {
        const int64_t now_ms  = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const bool    gun_now = FarCry5Stereo::Get()->game_gun_out();
        // gunthrottle3 (author 22 Nov 20:24Z): LB counts as a draw only while the
        // sidearm is not out yet. With it out, LB is the drive-and-shoot fire: his 21:23:19.8 A press just after shooting sent no RT and
        // the car stopped (0.0 m/s), and every A held while shooting got none.
        const bool pad_lb = (pXinputGamepad->wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0;
        if (btn_layout && (pXinputGamepad->wButtons & XINPUT_GAMEPAD_Y)) s_cg_y = true;
        if (btn_layout && ((pXinputGamepad->wButtons & XINPUT_GAMEPAD_Y) || (pad_lb && !gun_now && !cg_armed))) s_drive_draw_ms = now_ms;
        if (s_drive_gun_was.exchange(gun_now) && !gun_now) s_drive_gun_off_ms = now_ms;
        const bool gun_live = btn_layout && (gun_now || now_ms - s_drive_draw_ms.load() < 1000 || now_ms - s_drive_gun_off_ms.load() < 1500);
        static std::atomic<int> gt_said{ 0 };
        static std::atomic<bool> gt_was{ false }, gt_kept_was{ false };
        // gunthrottle2 (drivegunthrottle rt, default; author 16 Nov 10:01): his
        // 10:29 jetski and 10:31 car drives held A with the sidearm out and the vehicle got no throttle; the left stick pushed forward instead
        // (drivereadykeep) does not drive (the car went 4.0 -> 2.2 -> 0.9 -> 0.0 m/s with the stick at +1.00 for 3 s). In the trigger layout the
        // mod uses, the driver's only sidearm input is LB (start/stop_driveandshoot_autofire; the unholster and aim inputs on RT and LT exist only
        // in the stick-driving layout, research\2026-11-05_vehctl\PATCH9/PATCH10), so right A is RT while the sidearm is out. Not just after a Y
        // or LB (1 s), when the sidearm may still be coming out. Guard: a shot code call in the first 600 ms of such a press with no LB for
        // 500 ms means the game shot on RT: A goes back to sending no RT with the sidearm out until the layout ends (the next drive tries again).
        // gunthrottle3 (22 Nov): only the driver's own sidearm's shots count (fc5::bullet::driver_shot_calls, learnt from the shots that
        // follow LB). His 21:23:21.1 drive tripped on a shot 105 ms into his fourth A press, though his three presses before had sent RT
        // with no shot at all (and the 17 Nov drive's two): another character's gun. A then sent nothing for the rest of the drive.
        static std::atomic<bool>    gt_rt_was{ false }, gt_rt_bad{ false }, gt_rt_other_said{ false };
        static std::atomic<uint64_t> gt_rt_shots{ 0 }, gt_rt_other{ 0 };
        static std::atomic<int>     gt_other_said{ 0 };
        static std::atomic<int64_t> gt_rt_start{ 0 }, gt_lb_ms{ -100000 };
        if (btn_layout && (pXinputGamepad->wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER)) gt_lb_ms = now_ms;
        if (!btn_layout && gt_rt_bad.exchange(false)) spdlog::info("[Drive] drivegunthrottle rt: tried again at the next drive");
        const bool rt_ok = btn_layout && gun_now && fc5::drive::gun_throttle() == 2 && !gt_rt_bad.load() && now_ms - s_drive_draw_ms.load() >= 1000;
        if (btn_layout) fc5::bullet::note_drive_pad(pad_lb, btn.rt && rt_ok);
        if (!btn.rt || !rt_ok) gt_rt_was = false;
        if (btn.rt && rt_ok) {
            gt_was = false;
            if (!gt_rt_was.exchange(true)) {
                gt_rt_start = now_ms;
                gt_rt_shots = fc5::bullet::driver_shot_calls();
                gt_rt_other = fc5::bullet::other_shot_calls();
                gt_rt_other_said = false;
                if (gt_said.fetch_add(1) < 20) spdlog::info("[Drive] drivegunthrottle rt: right A held with the sidearm out: RT sent (the throttle)");
            }
            if (now_ms - gt_rt_start.load() < 600 && fc5::bullet::other_shot_calls() != gt_rt_other.load() && !gt_rt_other_said.exchange(true) &&
                gt_other_said.fetch_add(1) < 20)
                spdlog::info("[Drive] drivegunthrottle rt: another gun shot {} ms into an A press (not the driver's sidearm): A still drives",
                             now_ms - gt_rt_start.load());
            if (now_ms - gt_rt_start.load() < 600 && fc5::bullet::driver_shot_calls() != gt_rt_shots.load() && now_ms - gt_lb_ms.load() > 500) {
                gt_rt_bad = true;
                spdlog::warn("[Drive] drivegunthrottle rt: the driver's sidearm shot {} ms into an A press with no LB: A sends no RT with the sidearm out "
                             "until this drive ends", now_ms - gt_rt_start.load());
            } else {
                pXinputGamepad->bRightTrigger = 255;
            }
        } else if (btn.rt && gun_live) {
            if (!gt_was.exchange(true) && gt_said.fetch_add(1) < 20)
                spdlog::info("[Drive] drivegunthrottle: right A held with the sidearm {}: no RT (it would shoot){}",
                             gun_now ? "out" : now_ms - s_drive_gun_off_ms.load() < 1500 ? "just put away" : "being drawn (Y or LB just sent)",
                             fc5::drive::gun_throttle() == 1 ? "; the left stick pushed forward instead (drivegunthrottle stick)" : "");
            // drivereadykeep: while the sidearm is kept out the vehicle would otherwise never accelerate again: A pushes the left stick forward,
            // the game's throttle while shooting from a vehicle, whatever drivegunthrottle says.
            const bool kept_stick = s_drive_keep.load();
            if (kept_stick && !gt_kept_was.exchange(true) && gt_said.fetch_add(1) < 20)
                spdlog::info("[Drive] drivegunthrottle: right A held with the sidearm kept out (drivereadykeep): the left stick pushed forward instead of RT");
            if (!kept_stick) gt_kept_was = false;
            if ((fc5::drive::gun_throttle() == 1 || kept_stick) && !load_block) pXinputGamepad->sThumbLY = 32767;
        } else {
            gt_was = false;
            if (btn.rt) pXinputGamepad->bRightTrigger = 255;
        }
    }
    if (btn.lt) pXinputGamepad->bLeftTrigger = 255;
    // meleethrow (personal build): with a melee weapon in the hand the left trigger is the game's aim too (right trigger then throws it), and a
    // weapon let go in a swing is thrown (LT, then RT; past the fire gate).
    if (gesture.melee_lt || (gesture.melee_hold && lt_mod)) pXinputGamepad->bLeftTrigger = 255;
    if (gesture.melee_lt) pXinputGamepad->bRightTrigger = gesture.melee_rt ? 255 : 0;   // (0: a swing's own melee press would throw it before the aim is there)
    if (acts2_chain == 1) pXinputGamepad->bLeftTrigger = 255;   // takehands: the next kill's button
    else if (acts2_chain == 2) pXinputGamepad->bRightTrigger = 255;
    else if (acts2_chain == 3) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (rope.active) {
        // grapplepad: on the rope the triggers (and the right stick's climb) are the game's RT / LT as they are, whatever the sling, the fire gate
        // or the aim button said above; left X is B (let go); no weapon wheel (LB).
        pXinputGamepad->bRightTrigger = rope.rt;
        pXinputGamepad->bLeftTrigger  = rope.lt;
        pXinputGamepad->wButtons &= ~XINPUT_GAMEPAD_LEFT_SHOULDER;
        if (rope.b && !rope_keep) pXinputGamepad->wButtons |= XINPUT_GAMEPAD_B;
        if (rope_over) {   // ropeledge: the game's climb trigger
            pXinputGamepad->bRightTrigger = fc5::grapple::up_rt() ? 255 : 0;
            pXinputGamepad->bLeftTrigger  = fc5::grapple::up_rt() ? 0 : 255;
        }
    }
    if (load_block) {
        // loadpopup: a swing's melee press is the player's too; the gesture's buttons and the wheel's LB stay, and the left stick's click (loadmove: sprint).
        pXinputGamepad->wButtons &= gesture.buttons | (gesture.wheel ? XINPUT_GAMEPAD_LEFT_SHOULDER : 0) | XINPUT_GAMEPAD_LEFT_THUMB;
        pXinputGamepad->bRightTrigger = 0;
        pXinputGamepad->bLeftTrigger  = 0;
    }
    if (from_pad) fc5::throwtarget::note_pad(pXinputGamepad->sThumbLX, pXinputGamepad->sThumbLY, pXinputGamepad->sThumbRX, pXinputGamepad->sThumbRY, pXinputGamepad->wButtons, pXinputGamepad->bLeftTrigger, pXinputGamepad->bRightTrigger);   // [Moves]
    if (from_pad) fc5::drive::echo_sent(pXinputGamepad->wButtons, pXinputGamepad->bLeftTrigger, pXinputGamepad->bRightTrigger);   // drivepadecho
    // drive (FarCry5Drive.cpp, drivelog): the pad values this poll hands over while a control is in use, once a second for each caller
    // (the virtual pad's update, the game's own poll): whether the wheel's turn reaches the game's left stick (builder 5 Nov: the car's wheel stayed straight).
    if (drive.log && drive.style != fc5::drive::kNone && (drive.held[0] || drive.held[1] || drive.steer_on || drive.stick_on || drive.twist_on)) {
        static std::atomic<int64_t> last_ms[2]{};
        const int64_t t = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        if (t - last_ms[from_pad ? 1 : 0].load() >= 1000) {
            last_ms[from_pad ? 1 : 0] = t;
            const auto& g = *pXinputGamepad;
            spdlog::info("[Drive] sent ({}): left stick ({:+.2f}, {:+.2f}), right stick X {:+.2f}, RT {} LT {} LB {} buttons {:04x}{}; from the control: {} {:+.2f}{}{}",
                         from_pad ? "virtual pad" : "game's poll", g.sThumbLX / 32767.0f, g.sThumbLY / 32767.0f, g.sThumbRX / 32767.0f, (int)g.bRightTrigger,
                         (int)g.bLeftTrigger, (g.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) ? 1 : 0, (unsigned)g.wButtons, load_block ? " (load block: sticks not added)" : "",
                         drive.stick_on ? "stick" : "steer", drive.stick_on ? drive.sx : drive.steer,
                         drive.stick_on ? fmt::format(", {:+.2f}", drive.sy) : std::string{}, drive.twist_on ? fmt::format(", twist {:+.2f}", drive.twist) : std::string{});
        }
    }
}
