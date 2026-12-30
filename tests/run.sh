#!/bin/sh
# usage: S=<build dir> run.sh script.py [args]
here=$(cd "$(dirname "$0")" && pwd)
exec docker run --rm --network none -u "$(id -u):$(id -g)" --group-add "$(stat -c %g /dev/kvm)" \
	--device /dev/kvm -e S="$S" -e HOME=/tmp -v "$S:$S" -v "$here:$here:ro" ${IMAGE:-kos-wifi3} \
	timeout "${T:-100}" python3 -uB "$here/$@"
