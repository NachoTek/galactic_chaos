#!/usr/bin/env bash
set -euo pipefail
viewer_qmltest=$1
chooser_qml=$2
production_test=$3
"$viewer_qmltest" -input "$chooser_qml" -platform offscreen
QT_QPA_PLATFORM=offscreen "$production_test"
QT_QPA_PLATFORM=offscreen "$production_test" --record-routine-star-events
