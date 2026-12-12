reVC DualSense
==============

reVC (the re3 team's reverse-engineered GTA Vice City, from mrxenginner's fork) with full
PS5 DualSense support: lightbar, player LEDs, adaptive triggers, HD haptics, the
controller speaker, gyro aiming, the touchpad map and modern pad controls.

You need your own copy of GTA Vice City. This download contains no game files.

Full guide: https://github.com/1094767056/reVC/blob/dualsense/docs/DualSenseFX.md


Installing
----------

Unpack everything into your GTA Vice City folder (the one with gta-vc.exe and the
"data" folder) and allow it to replace files. Then start reVC from there.

Linux (x64)
  Install GLFW, OpenAL and mpg123 from your distribution:
    Debian/Ubuntu:  sudo apt install libglfw3 libopenal1 libmpg123-0
    Fedora:         sudo dnf install glfw openal-soft libmpg123
    Arch:           sudo pacman -S glfw openal mpg123
  SDL3 is included (lib/). Start it with ./reVC from the game folder, as your normal user.
  For HD haptics and the controller speaker, set the DualSense's sound card profile to
  "Off" in your sound settings (PipeWire/PulseAudio), so reVC can use it directly.

Windows (x64)
  Start reVC.exe. If the game sits in Program Files, settings and saves can't be
  written there: move the game to a normal folder or run reVC as administrator.
  Close Steam Input, DS4Windows and HidHide if the effects don't reach the controller.

macOS (Apple Silicon, macOS 15 or newer)
  Put reVC.app in the game folder. The app isn't signed by Apple: the first time,
  right-click it and choose Open (or run: xattr -dr com.apple.quarantine reVC.app).
  When the PS button is first pressed, allow the app to use it.


The controller
--------------

Everything works with the DualSense on a USB data cable. Over Bluetooth everything
works except the controller speaker (phone calls stay on your computer); HD haptics
there feel a bit coarser than on USB.
Options > Controls > Controller type > DualSense gives PS5 button prompts.
Options > Controls > DualSense has the everyday settings. The debug menu (Ctrl+M or
the PS button) has every detail.


Credits
-------

re3 / reVC by the re3 team. Fork by mrxenginner. DualSense support by 0x4140D1D0.
