#!/bin/bash
# Temporary: runs the app on a virtual screen and takes pictures of the 2D to BIM steps.
set -u
export AKRITI_HOME="$PWD/demo-home" DISPLAY=:99
mkdir -p "$AKRITI_HOME" /tmp/demo out
cp demo/house.dxf /tmp/demo/House.dxf
echo '{"a-wall":"walls","a-floor":"floor","s-cols":"columns"}' > "$AKRITI_HOME/bim-layers.json"
Xvfb :99 -screen 0 1600x1000x24 >/dev/null 2>&1 &
sleep 2
app=$(find "$PWD/build/linux-x64/bin" -maxdepth 1 -type f -executable \( -name shilpi -o -name akriti \) | head -1)
cp "$RUNNER_TEMP/dwg/akriti-dwg" "$(dirname "$app")/shilpi-dwg"
SHILPI_DEMO_PORT=47810 SHILPI_DEMO_CTL=/tmp/demo/cmd AKRITI_SCREENSHOT_FRAMES=100000000 AKRITI_ECHO_LOG=1 \
  "$app" /tmp/demo/House.dxf > app.log 2>&1 &
sleep 45
step() { echo "$1" > /tmp/demo/cmd; sleep "${2:-10}"; }
shot() { import -window root "out/$1.png"; echo "took $1"; }
shot 0-start
step "persona Draft"
step "draft ZOOM E"; shot 1-drawing
step "draft L2B"; shot 2-window
step count 20; shot 3-count
step make 40; shot 4-made
step close 5
step "persona Model" 15
step "MaxViewport" 10; shot 5-model
step "Isometric" 15; shot 5b-model-iso
step "persona Draft"
step "draft ZOOM E"; shot 6-plan
step "draft -LAYER OFF A-WALL,A-FLOOR,S-COLS,A-DOOR ~"; shot 7-plan-only
pkill -f "$app" || true
echo "---- app.log"; tail -80 app.log
for f in out/*.png; do
  convert "$f" -strip -colors 256 -define png:compression-level=9 "PNG8:$f.small"
  echo "=== PICTURE $(basename "$f")"; base64 -w 2000 "$f.small"; echo "=== END"
done
