cd /home/Ennard/Repos/powerwm
XDG_SESSION_ID=4 LIBSEAT_BACKEND=logind POWERWM_OUTPUT_CONNECTOR=521 nohup ./build/dev/powerwm_wayland_kms_compositor 6000 &
XDG_RUNTIME_DIR=/tmp/powerwm-xdg WAYLAND_DISPLAY=/tmp/powerwm-kms-wayland.sock \
  WINIT_UNIX_BACKEND=wayland alacritty
