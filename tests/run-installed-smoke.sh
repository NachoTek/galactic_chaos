#!/usr/bin/env bash
set -euo pipefail

build=$1
package_dir=$2
qmltestrunner=$3
activation_client=$4
bin_dir=$5
plasma_qml_dir=${6:-}
source_dir=$(cd "$(dirname "$0")/.." && pwd)

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
cmake --install "$build" --prefix "$stage"
mkdir "$stage/probes"
ln -s "$stage/$package_dir" "$stage/package"
cp "$source_dir/runtime/installed-import-probe.qml" "$stage/probes/"
env -u QML_IMPORT_PATH -u QML2_IMPORT_PATH "$qmltestrunner" -platform offscreen \
    -input "$stage/probes/installed-import-probe.qml"

if [[ -d "$plasma_qml_dir" ]]; then
    mkdir -p "$stage/tests/qml-components"
    cp "$source_dir/tests/qml-components/tst_mainload.qml" "$stage/tests/qml-components/"
    env -u QML_IMPORT_PATH -u QML2_IMPORT_PATH "$qmltestrunner" -platform offscreen \
        -input "$stage/tests/qml-components/tst_mainload.qml"
fi

WORLDSERVICE="$stage/$bin_dir/galactic-chaos-worldservice" ACTIVATION_CLIENT="$activation_client" \
    bash "$source_dir/tests/run-worldservice-activation.sh"
