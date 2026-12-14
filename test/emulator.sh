#!/bin/sh
# Starts a watch emulator next to the demo world (test/run.sh demo) and installs the watch app
# from the demo bridge, so address, linking and messages take the real route.
# Usage: emulator.sh start emery|gabbro|flint · emulator.sh shot FILE · emulator.sh pebble ARGS… · emulator.sh demo PATH ·
# emulator.sh say TEXT · emulator.sh touch tap X Y · emulator.sh touch drag X1 Y1 X2 Y2 · emulator.sh stop
set -eu
cd "$(dirname "$0")"
net=wristrix-test; box=$net-emulator
platform() { docker exec $box cat /platform; }
case "$1" in
start)
	docker rm -f $box >/dev/null 2>&1 || true
	docker run -d --name $box --network $net "${EMULATOR_IMAGE:-wristrix-emulator}" sleep infinity >/dev/null
	docker exec $box sh -c "echo $2 >/platform; curl -sSf -o /app.pbw http://demo:8080/get/wristrix.pbw"
	docker exec $box pebble install --emulator "$2" --vnc /app.pbw
	;;
shot)
	docker exec $box pebble screenshot --emulator "$(platform)" --vnc --scale "${SCALE:-2}" --no-open /shot.png >/dev/null 2>&1
	docker cp -q $box:/shot.png "$2"
	;;
touch) shift; docker cp -q touch.py $box:/touch.py; docker exec $box python3 /touch.py "$@" ;;
say) # answers the dictation that is started next
	docker exec $box sh -c "pkill -f 'pebble transcrib[e]' || true"
	docker exec -d $box pebble transcribe --emulator "$(platform)" --vnc "$2"; sleep 2 ;;
pebble) shift; cmd=$1; shift; docker exec $box pebble "$cmd" --emulator "$(platform)" --vnc "$@" ;;
demo) docker exec $box curl -sS "http://demo:8080/demo/$2" ;;
stop) docker rm -f $box >/dev/null ;;
esac
