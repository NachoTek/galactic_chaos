// Galactic Chaos wallpaper settings (#22, runtime half of #14).
//
// Plasma's wallpaper config dialog loads this page via the KPackage
// convention (contents/config/main.xml + contents/ui/configGeneral.qml) and
// binds every `cfg_<Key>` property here to the config entry of the same name.
// Only `Speed` is exposed: it is the debug pace multiplier from #11, which the
// WorldService already accepts at runtime through its additive `SetSpeed`
// method. The slider maps 0..100 logarithmically onto 0.25x..60x so the whole
// range is reachable with usable resolution at the low end.
//
// Changing the slider applies the new multiplier to the running service
// immediately, so the currently rendered World changes pace without a shell
// restart. `WorldServiceClient` here is a second, settings-owned client: the
// session bus is shared, so it talks to the same authoritative service that
// the wallpaper root subscribes to.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.nachotek.galacticchaos 1.0

ColumnLayout {
    id: page

    // Provided by the Plasma config dialog.
    property var configDialog
    property var parentLayout

    // Minimum/maximum of the debug multiplier (mirrors main.xml).
    readonly property real minimumSpeed: 0.25
    readonly property real maximumSpeed: 60

    // Written back to the wallpaper config group by the config dialog.
    property real cfg_speed: 1

    // Guards the slider <-> cfg_speed round trip.
    property bool syncing: false

    function clampSpeed(speed) {
        return Math.max(minimumSpeed, Math.min(maximumSpeed, speed))
    }

    // Slider position (0..100) -> multiplier, logarithmic.
    function speedFromPosition(position) {
        return Math.round(minimumSpeed * Math.pow(maximumSpeed / minimumSpeed, position / 100) * 100) / 100
    }

    // Multiplier -> slider position (0..100).
    function positionFromSpeed(speed) {
        return 100 * Math.log(clampSpeed(speed) / minimumSpeed) / Math.log(maximumSpeed / minimumSpeed)
    }

    // Push the configured multiplier to the simulation service. Harmless when
    // no service is running: the client records the error and retries when the
    // bus name owner appears.
    function applySpeed() {
        speedClient.setSpeed(clampSpeed(cfg_speed))
    }

    WorldServiceClient {
        id: speedClient
    }

    Component.onCompleted: {
        syncing = true
        speedSlider.value = positionFromSpeed(cfg_speed)
        syncing = false
        speedClient.refreshSpeed()
        // Opening the settings makes the persisted value authoritative for the
        // running service (the wallpaper root itself does not yet re-apply the
        // config on shell start; see docs/runtime-verification.md).
        applySpeed()
    }

    onCfg_speedChanged: {
        if (!syncing) {
            syncing = true
            speedSlider.value = positionFromSpeed(cfg_speed)
            syncing = false
        }
        applySpeed()
    }

    Kirigami.FormLayout {
        Layout.fillWidth: true

        RowLayout {
            Kirigami.FormData.label: "Simulation speed:"
            Layout.fillWidth: true

            QQC2.Label {
                text: page.clampSpeed(page.cfg_speed).toFixed(2) + "x"
                Layout.minimumWidth: Kirigami.Units.gridUnit * 4
                horizontalAlignment: Text.AlignRight
            }

            QQC2.Slider {
                id: speedSlider
                Layout.fillWidth: true
                from: 0
                to: 100
                stepSize: 1
                // Only user interaction writes back; programmatic syncs above
                // would otherwise fight the binding.
                onMoved: if (!page.syncing) page.cfg_speed = page.speedFromPosition(value)
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: "0.25x (slow motion) to 60x (fast forward)"
            }
        }

        QQC2.Label {
            Kirigami.FormData.label: "Service:"
            text: speedClient.speed.toFixed(2) + "x"
            opacity: 0.7
            font: Kirigami.Theme.smallFont
        }
    }

    Item {
        Layout.fillHeight: true
    }
}
