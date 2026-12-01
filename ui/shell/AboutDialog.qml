import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import TechieVideoEditor.Theme

// About dialog: version, runtime environment, technology stack, credits and copyright.
Popup {
    id: dialog

    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.motion.normal; easing.type: Easing.OutCubic }
            NumberAnimation { property: "scale"; from: 0.96; to: 1; duration: Theme.motion.normal; easing.type: Easing.OutCubic }
        }
    }

    modal: true
    focus: true
    anchors.centerIn: Overlay.overlay
    width: 540
    height: Math.min(implicitHeight, (Overlay.overlay ? Overlay.overlay.height : 800) - Theme.space.xl * 2)
    padding: Theme.space.xl
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    readonly property var info: (typeof tveAppInfo !== "undefined" && tveAppInfo) ? tveAppInfo : ({
        version: Qt.application.version || "0.0.1",
        qtVersion: "",
        graphicsApi: "Qt RHI",
        platform: Qt.platform.os,
        buildType: "Release",
        language: "C++20",
        donateUrl: "https://buy.stripe.com/9B67sK10hgWN7037qp5kk00"
    })

    background: Rectangle {
        radius: Theme.radius.l
        color: Theme.color.surface
        border.color: Theme.color.borderStrong
        border.width: 1
    }

    Overlay.modal: Rectangle {
        color: Qt.alpha(Theme.color.canvas, 0.65)
    }

    component InfoRow: RowLayout {
        property string label
        property string value
        Layout.fillWidth: true
        spacing: Theme.space.m
        Text {
            text: parent.label
            font: Theme.type.label
            color: Theme.color.textSecondary
            Layout.preferredWidth: 120
        }
        Text {
            text: parent.value
            font: Theme.type.body
            color: Theme.color.textPrimary
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.space.l

        // Header: app mark, name, version pill, close button
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.m

            Rectangle {
                width: 44
                height: 44
                radius: Theme.radius.l
                color: Theme.color.accent
                Icon {
                    anchors.centerIn: parent
                    name: "play"
                    size: 20
                    color: Theme.color.textOnAccent
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                RowLayout {
                    spacing: Theme.space.s
                    Text {
                        text: qsTr("TechieVideoEditor")
                        font: Theme.type.title
                        color: Theme.color.textPrimary
                    }
                    Rectangle {
                        implicitWidth: verLabel.implicitWidth + 14
                        implicitHeight: 22
                        radius: Theme.radius.round
                        color: Theme.color.accentSubtle
                        border.color: Qt.alpha(Theme.color.accent, 0.4)
                        Text {
                            id: verLabel
                            anchors.centerIn: parent
                            text: "v" + dialog.info.version
                            font: Theme.type.caption
                            color: Theme.color.accentText
                        }
                    }
                }
                Text {
                    text: qsTr("Native GPU-accelerated desktop video editor for macOS, Windows and Linux.")
                    font: Theme.type.caption
                    color: Theme.color.textSecondary
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }
            }

            IconButton {
                iconName: "close"
                tip: qsTr("Close")
                onClicked: dialog.close()
            }
        }

        // Version & runtime details
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: runtimeCol.implicitHeight + Theme.space.m * 2
            radius: Theme.radius.m
            color: Theme.color.surfaceRaised
            border.color: Theme.color.borderSubtle

            ColumnLayout {
                id: runtimeCol
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: Theme.space.m }
                spacing: Theme.space.xs

                Text {
                    text: qsTr("Version & Runtime")
                    font: Theme.type.heading
                    color: Theme.color.textPrimary
                    Layout.bottomMargin: Theme.space.xs
                }
                InfoRow { label: qsTr("Version"); value: dialog.info.version + " (" + dialog.info.buildType + ")" }
                InfoRow { label: qsTr("Platform"); value: dialog.info.platform }
                InfoRow { label: qsTr("Graphics"); value: "Qt RHI · " + dialog.info.graphicsApi }
                InfoRow { label: qsTr("Framework"); value: dialog.info.qtVersion ? ("Qt " + dialog.info.qtVersion + " · " + dialog.info.language) : dialog.info.language }
            }
        }

        // Technology stack
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: stackCol.implicitHeight + Theme.space.m * 2
            radius: Theme.radius.m
            color: Theme.color.surfaceRaised
            border.color: Theme.color.borderSubtle

            ColumnLayout {
                id: stackCol
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: Theme.space.m }
                spacing: Theme.space.xs

                Text {
                    text: qsTr("Technology Stack")
                    font: Theme.type.heading
                    color: Theme.color.textPrimary
                    Layout.bottomMargin: Theme.space.xs
                }
                InfoRow { label: qsTr("UI & GPU"); value: qsTr("C++20, Qt 6 Quick, Qt RHI (Metal, Direct3D 11, OpenGL)") }
                InfoRow { label: qsTr("Media & Audio"); value: qsTr("FFmpeg, miniaudio, ThorVG, VST3 & OpenFX") }
                InfoRow { label: qsTr("On-device AI"); value: qsTr("whisper.cpp, RNNoise, ONNX Runtime") }
                InfoRow { label: qsTr("Interchange"); value: qsTr("OpenTimelineIO, Final Cut Pro XML, EDL") }
            }
        }

        Divider { Layout.fillWidth: true }

        // Credits, copyright & close
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space.m

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Text {
                    text: qsTr("Developed and Crafted By Rajkumar Jayakumar.")
                    font: Theme.type.body
                    color: Theme.color.textPrimary
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    spacing: 4
                    Text {
                        text: qsTr("Copyrights to")
                        font: Theme.type.caption
                        color: Theme.color.textSecondary
                    }
                    Text {
                        text: "rajutechie.com"
                        font: Theme.type.caption
                        color: Theme.color.accentText
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: Qt.openUrlExternally("https://rajutechie.com")
                        }
                    }
                }
            }

            TextButton {
                objectName: "aboutDonateButton"
                text: qsTr("Donate")
                iconName: "heart"
                variant: "primary"
                tip: qsTr("Support TechieVideoEditor via Stripe (opens in browser)")
                onClicked: Qt.openUrlExternally(dialog.info.donateUrl || "https://buy.stripe.com/9B67sK10hgWN7037qp5kk00")
            }

            TextButton {
                objectName: "aboutCloseButton"
                text: qsTr("Close")
                variant: "secondary"
                onClicked: dialog.close()
            }
        }
    }
}
