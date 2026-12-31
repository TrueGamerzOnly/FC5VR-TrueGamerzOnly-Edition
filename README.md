# Far Cry 5 VR: TrueGamerzOnly Edition

> [!IMPORTANT]
> ## CONTROLS: read these before you play
> **[All controls](#controls)** | **[New in v1.4](#new-in-v14)** | **[Climbing, hook, parachute, wingsuit](#new-in-v12)** | **[Throwing, scopes, holsters](#from-v10-and-v11)**
>
> Quick start: **click both thumbsticks in** (or F11) = the mod's menu. **Right shoulder** = weapon 1, **left shoulder** = weapon 2. **Hold X and move your left hand** = weapon wheel. **Wrap one hand round your other forearm** = heal.

> **This does not work on its own. You need the original mod, [Far Cry 5 VR 1.1.4 nightly](https://github.com/Homflattovr/FarcryVVR_Release/releases/tag/v1.1.4-nightly), installed first.**
> Stay on 1.1.4: this version has not been tested with any newer original, and updating the original removes this version.

An unofficial modified version of [Far Cry 5 VR by Homflattovr](https://github.com/Homflattovr/FarcryVVR_Release). All credit for the original mod goes to them. You can [support them on Ko-fi](https://ko-fi.com/homard47885).

This version adds more things to do with your hands: climbing ladders and ropes, vaulting, throwing the grappling hook, flying the wingsuit and parachute with your arms, passing your gun from hand to hand, and more. See the [full change list](CHANGELIST.md).

## You need
The original mod, [version 1.1.4 nightly](https://github.com/Homflattovr/FarcryVVR_Release/releases/tag/v1.1.4-nightly), installed and working first. This version only replaces one of its files, `dxgi.dll`, and does nothing without the original.

## Install
1. Download the zip from this page's **Releases** section. Don't use the green Code button, that only gives you the source.
2. Close the game.
3. In the game's `bin` folder, copy `dxgi.dll` and `fc5vr_settings.txt` somewhere safe.
4. Extract the zip's `bin` folder into the game folder and replace `dxgi.dll`.

To uninstall, close the game and put your two copies back. Installing or updating the original mod also replaces this version.

## Settings
Everything new is on by default. Press **F11** in the game to change it.

## Reporting bugs
Please open an issue here, not with the original author. Include:
- What you were doing, and what happened
- Your headset, and how it connects to your PC
- The file `fc5vr_log.txt` from the game's `bin` folder, copied before you start the game again

Tested on a Quest 3S with Virtual Desktop. Other setups may behave differently.

## Source and licence
The mod's code is under the [MIT licence](LICENSE). `source/changes.patch` has every code change against the original 1.1.4 nightly source, and `source/changed-files` has the full files. [ACKNOWLEDGMENTS.txt](ACKNOWLEDGMENTS.txt) lists everyone the original mod builds on, and the `licences` folder has the licences of the libraries built in.

This software contains source code provided by NVIDIA Corporation. The DLSS runtime (`nvngx_dlss.dll`) is not included.

Far Cry 5 is a trademark of Ubisoft. Not made or endorsed by Ubisoft, NVIDIA or Homflattovr.
# Controls

## New in v1.4

**Heavy attack** (melee weapons, not fists)
- Raise the weapon over your shoulder, keep it still until it buzzes, then swing forward

**Throw a melee weapon**
- Hold your other hand's trigger, swing and let go of grip

**Heal**
- Move one hand one and a half times round your other forearm, like wrapping a bandage

**On fire, or bees**
- Fire: shake or pat with either hand, three times quickly
- Bees: pat your arm or body with an open hand

**Revive**
- Put both hands together over the person and push down in a rhythm

**Bodies**
- Search: close your hand on the body
- Carry: raise your closed hand about 20 cm, or grab again within 10 seconds
- Put down: open your hand

**Use things** (when the game shows its prompt)
- Reach out with your free hand and keep grip closed until it's done

**Takedowns**
- Behind an enemy, with the prompt up: grip ahead of you
- Then: flick a hand forward for a throwing knife, or grip at your hip for the pistol

**Zipline**
- Grab: reach up and hold grip on the cable
- Let go: open your hand

**Companions**
- Send: point with your index finger (grip closed, finger off the trigger) and hold still until the laser turns green
- Send the second one too: keep pointing
- Call them back: wave a raised open hand

**Weapon wheel**
- Hold X and move your left hand toward the weapon, then let go of X

**Map and binoculars**
- Map: with empty hands, put your fists together, then pull them apart
- Binoculars: raise both hands to your eyes

**Helicopters**
- Hold the stick with grip and tilt your controller

**Get out of a vehicle**
- Hold grip beside you with your left hand and push outwards

## New in v1.2

**Ladders** (get on the normal way)
- Climb: hold grip and pull your hand down, then swap hands
- Climb down: hold grip and push your hand up
- Hang still: let go with both hands

**Vaulting and ledges**
- Low walls and railings: put one or two hands on top, hold grip, push down
- High walls: put both hands on top, hold both grips, pull down
- Catch a ledge in mid-air: close both grips on it

**Grappling hook**
- Take the hook: look at a grapple point and hold grip with an empty hand
- Throw it: swing toward the point and let go of grip
- Climb the rope: hold grip and pull down, hand over hand
- Slide down: hold the left trigger
- Swing: hold the rope and pull it toward you
- Climb over the edge at the top: keep pulling
- Let go of the rope: open both hands (you will fall)
- Rope to rope (untested): hang by one hand, reach out to the side with the other, hold grip, then throw at the next point

**Parachute** (open it the normal way)
- Take the handles: hold grip beside your head with each hand
- Glide ahead: hands up
- Turn: pull one side down
- Brake: pull both down

**Wingsuit** (open it the normal way, then let go of the left stick)
- Glide: arms straight out to the sides, no buttons needed
- Turn: tilt your arms like a plane's wings
- Dive: both arms down, or behind your back
- Climb: both arms raised
- The left stick still works and overrides your arms

**Pass your gun to the other hand**
- Hold your free hand's grip next to the gun hand, then let go with the gun hand

**Rock**
- Take it: hold the left trigger and push the right stick down
- Throw it: swing and let go of grip. If it's in your left hand, letting go of the left trigger works too
- Put it away: press the rock button again

**Throwing knives and melee weapons**
- Look at someone until the orange ring shows, then swing and let go. Raise melee weapons first

**Sidearm in vehicles**
- Draw it: hold the right grip away from the wheel or handlebars
- Put it away: tap the right grip, let go of it at your hip, or grab the wheel

## From v1.0 and v1.1

**Throwables**
- Grenade: hold grip on it with your other hand and pull the pin away
- Molotov, dynamite, pipe bomb: hold your other hand's grip next to it until it's lit
- Throw: swing and let go of grip
- Quick throw: with a gun in one hand, take a throwable off your chest with the other, swing and let go. No pin or lighter needed

**Melee weapons**
- Throw: hold your other hand's trigger, swing forward and let go of grip

**Scope zoom**
- Hold the scope with your free hand's grip, then push the other hand's stick up or down

**Mounted guns**
- Hold a handle with grip and move your hands to aim
- Turn with the gun: hold a handle and push the right stick left or right

**Weapons on your body**
- Right shoulder: slot 1. Left shoulder: slot 2
- Chest: only holds a weapon you put there
- Take a weapon with grip, using either hand (except the bow)

**Planes**
- Hold the flight stick with grip and tilt your controller
