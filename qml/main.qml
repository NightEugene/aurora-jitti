import QtQuick 2.6
import QtQuick.Window 2.2
import QtSensors 5.0
import Nemo.KeepAlive 1.2
import Sailfish.Silica 1.0
import Aurora.Controls 1.0 as Aurora
import "components"
import "js/ChatLinks.js" as ChatLinks

ApplicationWindow {
    id: rootWindow
    statusbarScheme: Theme.LightOnDark
    statusbarBackgroundColor: "#101216"
    statusbarOpacity: 1.0
    property var conferencePage: null
    cover: Component {
        CoverBackground {
            id: conferenceCover
            transparent: false
            palette.colorScheme: Theme.LightOnDark
            palette.primaryColor: "white"
            palette.secondaryColor: "#a9b0bd"
            Rectangle { anchors.fill: parent; color: "#101216" }
            Item {
                id: coverContent
                anchors { left: parent.left; right: parent.right; top: parent.top; bottom: parent.bottom }
                anchors.leftMargin: Theme.paddingMedium
                anchors.rightMargin: Theme.paddingMedium
                anchors.bottomMargin: Theme.iconSizeSmall + 2*Theme.paddingLarge
            Column {
                anchors.centerIn: parent
                width: parent.width
                spacing: Theme.paddingSmall
                Label { palette.colorScheme: conferenceCover.palette.colorScheme; palette.primaryColor: conferenceCover.palette.primaryColor; palette.secondaryColor: conferenceCover.palette.secondaryColor; color: "white"; width: parent.width; text: rootWindow.conferencePage ? rootWindow.conferencePage.coverRoom : ""; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.pixelSize: Theme.fontSizeSmall; wrapMode: Text.Wrap; maximumLineCount: 3; truncationMode: TruncationMode.Fade; visible: text.length > 0 }
                Label { palette.colorScheme: conferenceCover.palette.colorScheme; palette.primaryColor: conferenceCover.palette.primaryColor; palette.secondaryColor: conferenceCover.palette.secondaryColor; color: "#a9b0bd"; width: parent.width; text: appController.inRoom ? qsTr("В конференции") : appController.busy ? qsTr("Подключение…") : qsTr("Не подключено"); horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.pixelSize: Theme.fontSizeExtraSmall; wrapMode: Text.Wrap }
            }
            }
            CoverActionList {
                CoverAction {
                    iconSource: appController.microphoneEnabled ? "file:///usr/share/ru.nighteugene.jitti/icons/cover-mic.svg" : "file:///usr/share/ru.nighteugene.jitti/icons/cover-mute.svg"
                    onTriggered: { if (appController.microphoneControlReady) appController.toggleMicrophone() }
                }
                CoverAction {
                    iconSource: appController.cameraEnabled ? "file:///usr/share/ru.nighteugene.jitti/icons/cover-video-on.svg" : "file:///usr/share/ru.nighteugene.jitti/icons/cover-video-off.svg"
                    onTriggered: { if (appController.cameraControlReady) appController.toggleCamera() }
                }
                CoverAction {
                    iconSource: appController.inRoom || appController.busy ? "file:///usr/share/ru.nighteugene.jitti/icons/cover-cancel.svg" : "file:///usr/share/ru.nighteugene.jitti/icons/cover-play.svg"
                    onTriggered: {
                        if (appController.inRoom) appController.leaveRoom()
                        else if (appController.busy) appController.cancel()
                        else if (rootWindow.conferencePage) rootWindow.conferencePage.joinFromCover()
                    }
                }
            }
        }
    }
    width: Screen.width
    height: Screen.height
    visible: true
    allowedOrientations: Orientation.All
    DisplayBlanking { preventBlanking: appController.inRoom }
    OrientationSensor {
        active: appController.cameraPreviewActive || (appController.inRoom && appController.cameraEnabled)
        onReadingChanged: {
            var degrees = reading.orientation === OrientationReading.TopUp ? 0
                        : reading.orientation === OrientationReading.LeftUp ? 90
                        : reading.orientation === OrientationReading.TopDown ? 180
                        : reading.orientation === OrientationReading.RightUp ? 270 : -1
            if (degrees >= 0) appController.setCameraOrientation(degrees)
        }
    }
    initialPage: Component {
        Page {
            id: page
            palette.colorScheme: Theme.LightOnDark
            palette.primaryColor: "white"
            palette.secondaryColor: "#a9b0bd"
            objectName: "conferencePage"
            allowedOrientations: Orientation.All
            property real u: Math.min(width, height) / 540
            property color conferenceBackground: "#080a0d"
            background: Rectangle { color: appController.inRoom ? page.conferenceBackground : "#101216" }
            Keys.onPressed: {
                if ((Qt.inputMethod.visible || panel.length > 0) && (event.key === Qt.Key_Back || event.key === Qt.Key_Escape)) {
                    handleBackGesture()
                    event.accepted = true
                }
            }
            MouseArea {
                anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom
                width: 48*page.u; z: 40; visible: Qt.inputMethod.visible || page.panel.length > 0
                preventStealing: true
                property real startX: 0
                property real startY: 0
                onPressed: { startX = mouse.x; startY = mouse.y }
                onPositionChanged: {
                    if (pressed && mouse.x - startX > 75*page.u && Math.abs(mouse.y - startY) < 100*page.u)
                        page.handleBackGesture()
                }
            }
            property bool joinMicrophone: false
            property bool joinCamera: false
            property string roomList: "favorites"
            function updatePreview() { appController.setPreviewEnabled((appController.inRoom ? appController.cameraEnabled : joinCamera) && !appController.busy) }
            onJoinCameraChanged: updatePreview()
            property bool tileView: false
            property var overviewTiles: {
                var participants = appController.participantDetails
                var sources = appController.remoteVideoSources
                var names = appController.remoteVideoNames
                var result = [], assigned = {}
                for (var i = 0; i < participants.length; ++i) {
                    var participant = participants[i]
                    var tracks = []
                    if (participant.own) {
                        if (appController.cameraEnabled || appController.screenSharing) tracks.push("local")
                    } else {
                        var announced = participant.sources || []
                        for (var j = 0; j < announced.length; ++j)
                            if (sources.indexOf(announced[j]) >= 0) tracks.push(announced[j])
                    }
                    if (!tracks.length) tracks.push("")
                    for (var k = 0; k < tracks.length; ++k) {
                        var source = tracks[k]
                        if (source.length) assigned[source] = true
                        result.push({source: source, participant: participant,
                                     title: (source && source !== "local" ? names[source] : "") || participant.name,
                                     avatar: participant.avatarUrl || ""})
                    }
                }
                for (var n = 0; n < sources.length; ++n)
                    if (!assigned[sources[n]]) result.push({source: sources[n], participant: null,
                        title: names[sources[n]] || qsTr("Участник"), avatar: ""})
                return result
            }
            property bool controlsVisible: true
            property bool landscape: width > height
            property bool qualityExpanded: false
            function handleBackGesture() {
                if (Qt.inputMethod.visible) { hideEntryKeyboard(); return }
                if (panel.length) { qualityExpanded = false; panel = ""; focus = true }
            }
            property string panel: ""
            property string chatTab: "chat"
            property bool creatingPoll: false
            property int pollOptionCount: 2
            property var pollSelections: ({})
            function setPollChoice(id, index, current) {
                var changed = {}, old = pollSelections[id]
                for (var key in pollSelections) changed[key] = pollSelections[key]
                var choices = old ? old.slice() : current.slice()
                choices[index] = !choices[index]; changed[id] = choices; pollSelections = changed
            }
            function clearPollChoice(id) {
                var changed = {}
                for (var key in pollSelections) if (key !== id) changed[key] = pollSelections[key]
                pollSelections = changed
            }
            property string selectedSource: ""
            property string selectedParticipant: ""
            property string selectedName: ""
            property double joinedAt: 0
            property int elapsed: 0
            property string toast: ""
            property string stageSource: {
                if (selectedParticipant.length) {
                    var participants = appController.participantDetails
                    for (var i=0; i<participants.length; i++) {
                        if (participants[i].id !== selectedParticipant) continue
                        if (participants[i].own) return (appController.cameraEnabled || appController.screenSharing) && appController.localVideoFrameNumber > 0 ? "local" : ""
                        var sources = participants[i].sources || []
                        for (var j=0; j<sources.length; j++)
                            if (appController.remoteVideoSources.indexOf(sources[j]) >= 0) return sources[j]
                        return ""
                    }
                }
                if (appController.remoteVideoSources.indexOf(selectedSource) >= 0) return selectedSource
                if (appController.remoteVideoSources.length) return appController.remoteVideoSources[0]
                return (appController.cameraEnabled || appController.screenSharing) && appController.localVideoFrameNumber > 0 ? "local" : ""
            }
            property string stageName: selectedParticipant.length ? selectedName
                    : stageSource === "local" || stageSource === "" ? appController.savedName
                    : appController.remoteVideoNames[stageSource] || qsTr("Участник")
            function avatarFor(source, participantId) {
                var participants = appController.participantDetails
                for (var i = 0; i < participants.length; ++i) {
                    var participant = participants[i]
                    if ((participantId && participant.id === participantId)
                            || (!participantId && source === "local" && participant.own)
                            || (!participantId && participant.sources && participant.sources.indexOf(source) >= 0))
                        return participant.avatarUrl || ""
                }
                return ""
            }
            function selectParticipant(participant) {
                tileView = false
                selectedParticipant = participant.id
                selectedName = participant.name
                selectedSource = ""
            }
            function selectVideo(source) { tileView = false; selectedParticipant = ""; selectedSource = source }
            function applyMeetingLink(showError) {
                if (!/^https?:\/\//i.test(roomField.text.trim())) return true
                var meeting = appController.parsePastedMeetingLink(roomField.text)
                if (!meeting.room) {
                    if (showError) {
                        roomField.errorHighlight = true
                        roomField.focus = true
                        page.notify(qsTr("Некорректная ссылка встречи. Нужен адрес сервера и комнаты."))
                    }
                    return false
                }
                serverField.text = meeting.server
                roomField.text = meeting.room
                roomField.errorHighlight = false
                return true
            }
            function hideEntryKeyboard() {
                roomField.focus = false
                nameField.focus = false
                serverField.focus = false
                accountName.focus = false
                accountPassword.focus = false
                page.forceActiveFocus()
                Qt.inputMethod.hide()
                dismissKeyboard.restart()
            }
            Timer { id: dismissKeyboard; interval: 1; onTriggered: Qt.inputMethod.hide() }
            function handleStageClick() {
                if (panel === "participants") {
                    panel = ""
                    return
                }
                controlsVisible = !controlsVisible
                if (!controlsVisible) panel = ""
            }
            function notify(text) { toast = text; toastTimer.restart() }
            function togglePanel(name) { controlsVisible = true; panel = panel === name ? "" : name }
            function updateCameraOrientation() {
                var degrees = orientation === Qt.LandscapeOrientation ? 90
                            : orientation === Qt.InvertedPortraitOrientation ? 180
                            : orientation === Qt.InvertedLandscapeOrientation ? 270 : 0
                appController.setCameraOrientation(degrees)
            }
            function duration(seconds) {
                var m = Math.floor(seconds/60), s = seconds%60
                return (m >= 60 ? Math.floor(m/60) + ":" + (m%60<10 ? "0" : "") : "")
                        + (m%60) + ":" + (s<10 ? "0" : "") + s
            }
            function react(key) {
                if (!appController.sendReaction(key)) notify(qsTr("Реакции пока недоступны. Попробуйте ещё раз."))
                panel = ""
            }
            onStageSourceChanged: appController.setStageVideo(stageSource)
            onOrientationChanged: updateCameraOrientation()
            onPanelChanged: { appController.setChatOpen(panel === "chat" && chatTab === "chat"); appController.setPollsOpen(panel === "chat" && chatTab === "polls") }
            onChatTabChanged: { appController.setChatOpen(panel === "chat" && chatTab === "chat"); appController.setPollsOpen(panel === "chat" && chatTab === "polls") }
            property string coverRoom: roomField.text.trim()
            function joinFromCover() { joinButton.join() }
            Component.onCompleted: { rootWindow.conferencePage = page; updateCameraOrientation() }
            Timer { id: toastTimer; interval: 3500; onTriggered: page.toast = "" }
            Timer {
                interval: 1000; repeat: true; running: appController.inRoom
                onTriggered: page.elapsed = Math.floor((Date.now() - (appController.conferenceStartedAt || page.joinedAt))/1000)
            }
            Connections {
                target: appController
                onSavedNameChanged: { if(!nameField.activeFocus && nameField.text!==appController.savedName) nameField.text=appController.savedName; if(!profileNameField.activeFocus && profileNameField.text!==appController.savedName) profileNameField.text=appController.savedName }

                onMeetingLinkReceived: {
                    profileNameField.finishNameEditing()
                    nameField.finishNameEditing()
                    serverField.text = server; roomField.text = room
                    nameField.text = appController.savedName
                    roomField.errorHighlight = false
                    page.panel = ""; page.hideEntryKeyboard()
                    if (room.trim().length) joinButton.join()
                }
                onVideoQualityChanged: page.updatePreview()
                onBusyChanged: page.updatePreview()
                onMediaControlsChanged: page.updatePreview()
                onConnectionFailed: { page.hideEntryKeyboard(); page.notify(reason) }
                onCameraIndexChanged: { cameraChoice.currentIndex = appController.cameraIndex; page.updatePreview() }
                onInRoomChanged: {
                    page.updatePreview()
                    page.controlsVisible = true
                    page.panel = ""
                    page.selectedSource = ""
                    page.selectedParticipant = ""
                    reactionToast.clear()
                    page.pollSelections = ({})
                    page.creatingPoll = false
                    if (appController.inRoom) { accountPassword.text = ""; page.joinedAt = Date.now(); page.elapsed = 0; page.hideEntryKeyboard() }
                    else if (appController.canRetry) {
                        page.joinMicrophone = appController.microphoneEnabled
                        page.joinCamera = appController.cameraEnabled
                    }
                }
                onParticipantDetailsChanged: {
                    if (!page.selectedParticipant.length) return
                    var participants = appController.participantDetails
                    for (var i=0; i<participants.length; i++) {
                        if (participants[i].id === page.selectedParticipant) { page.selectedName = participants[i].name; return }
                    }
                    page.selectedParticipant = ""
                }
                onReactionReceived: {
                    if (appController.inRoom) reactionToast.show(name, reaction)
                }
            }
            Connections {
                target: audioInputs
                onInputsChanged: { microphoneChoice.currentIndex = audioInputs.currentIndex }
                onError: page.notify(message)
            }
            Rectangle { anchors.fill: parent; color: appController.inRoom ? page.conferenceBackground : "#101216" }

            Item {
                id: topBar; z: 25
                anchors.top: parent.top; width: parent.width
                visible: appController.inRoom && page.controlsVisible
                height: visible ? appBar.height : 0
                Aurora.AppBar { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                    id: appBar
                    width: parent.width
                    headerText: appController.inRoom ? roomField.text : "Джитти"
                    background: false
                    divider: false
                    Aurora.AppBarSpacer {
                        fixedWidth: conferenceTime.implicitWidth + 24*page.u
                        Text {
                            id: conferenceTime
                            anchors.right: parent.right
                            anchors.rightMargin: 12*page.u
                            anchors.verticalCenter: parent.verticalCenter
                            text: page.duration(page.elapsed)
                            color: "#a9b0bd"
                            font.pixelSize: 19*page.u
                        }
                    }
                    Aurora.AppBarSpacer {}
                    Aurora.AppBarButton { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                        icon.source: "qrc:/assets/icons/overview.svg"
                        Accessible.name: qsTr("Общий план")
                        color: page.tileView ? "#4b8cff" : "white"
                        onClicked: page.tileView = !page.tileView
                    }
                    Aurora.AppBarButton { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                        id: peopleButton
                        icon.source: "image://theme/icon-splus-people"
                        text: appController.participantDetails.length.toString()
                        Accessible.name: qsTr("Участники")
                        color: "white"
                        onClicked: page.togglePanel("participants")
                    }
                    Aurora.AppBarButton { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                        icon.source: "image://theme/icon-splus-more"
                        Accessible.name: qsTr("Меню")
                        onClicked: conferenceMenu.open()
                        Aurora.PopupMenu {
                            id: conferenceMenu
                            Aurora.PopupMenuItem { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; text: qsTr("Настройки"); icon.source: "image://theme/icon-m-setting-alt"; onClicked: { conferenceMenu.close(); page.togglePanel("settings") } }
                            Aurora.PopupMenuItem { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                                text: appController.screenSharing ? qsTr("Остановить трансляцию экрана") : qsTr("Транслировать экран")
                                icon.source: "image://theme/icon-m-device"
                                enabled: appController.screenControlReady
                                onClicked: { conferenceMenu.close(); appController.toggleScreenSharing() }
                            }
                            Aurora.PopupMenuItem { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; text: qsTr("Профиль"); icon.source: "image://theme/icon-m-person"; onClicked: { conferenceMenu.close(); page.togglePanel("profile") } }
                        }
                    }

                }
            }
            MouseArea {
                anchors.fill: parent; z: 26
                visible: ["settings", "profile", "camera", "microphone"].indexOf(page.panel) >= 0
                onClicked: { page.panel = ""; page.focus = true; Qt.inputMethod.hide() }
            }
            Rectangle {
                id: devicePanel
                property bool bottomPanel: !appController.inRoom || page.panel === "camera" || page.panel === "microphone"
                z: 27; x: appController.inRoom ? toolbar.sideInset : 0; width: parent.width - x
                anchors.top: bottomPanel ? undefined : topBar.bottom
                anchors.bottom: bottomPanel ? parent.bottom : undefined
                anchors.bottomMargin: appController.inRoom ? toolbar.bottomInset : 0
                visible: ["settings", "profile", "camera", "microphone"].indexOf(page.panel) >= 0
                height: Math.min(deviceContent.height + 16*page.u, page.height - topBar.height - (appController.inRoom ? toolbar.bottomInset : 0))
                color: "#272e39"
                MouseArea { anchors.fill: parent }
                SilicaFlickable {
                    anchors.fill: parent; anchors.margins: 8*page.u; contentHeight: deviceContent.height; clip: true
                    Column {
                        id: deviceContent; width: parent.width; spacing: 8*page.u
                        TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                            id: serverField; width: parent.width
                            visible: page.panel === "settings" && !appController.inRoom
                            label: qsTr("Сервер"); text: appController.savedServer
                            inputMethodHints: Qt.ImhUrlCharactersOnly; enabled: !appController.busy
                        }
                        TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                            id: profileNameField; width: parent.width; visible: page.panel === "profile"
                            property bool nameEditing: false
                            function finishNameEditing() {
                                if (!nameEditing) return
                                nameEditing = false
                                appController.saveDisplayName(text)
                                appController.flushDisplayName()
                            }
                            label: qsTr("Ваше имя"); placeholderText: qsTr("Отображаемое имя")
                            text: appController.savedName
                            inputMethodHints: Qt.ImhNoPredictiveText
                            onTextChanged: { if (activeFocus) nameEditing = true }
                            onActiveFocusChanged: { if (activeFocus) nameEditing = true; else finishNameEditing() }
                            onVisibleChanged: { if (!visible) finishNameEditing() }
                            enabled: !appController.busy
                            EnterKey.iconSource: "image://theme/icon-m-enter-accept"
                            EnterKey.onClicked: { page.panel=""; Qt.inputMethod.hide() }
                        }
                        Text { width: parent.width; visible: page.panel === "profile" && appController.inRoom; text: qsTr("Имя обновляется для всех участников конференции"); color: "#a9b0bd"; wrapMode: Text.Wrap; font.pixelSize: 16*page.u }
                        TextSwitch { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                            width: parent.width; visible: page.panel === "settings"; text: qsTr("Звуки событий")
                            checked: appController.notificationSoundsEnabled; automaticCheck: false
                            onClicked: appController.notificationSoundsEnabled = !appController.notificationSoundsEnabled
                        }
                        Column {
                            width: parent.width; visible: page.panel === "settings"; spacing: 4*page.u
                            BackgroundItem {
                                width: parent.width; height: 88*page.u
                                onClicked: page.qualityExpanded = !page.qualityExpanded
                                Column {
                                    anchors.left: parent.left; anchors.leftMargin: 16*page.u
                                    anchors.verticalCenter: parent.verticalCenter; width: parent.width - 48*page.u
                                    Text { text: qsTr("Качество видео"); color: "white"; font.pixelSize: 18*page.u }
                                    Text { width: parent.width; text: [qsTr("Экономия · 240p"), qsTr("Баланс · 480p"), qsTr("Высокое · 720p")][appController.videoQuality]; color: "#8cb4ff"; font.pixelSize: 18*page.u; wrapMode: Text.Wrap }
                                }
                            }
                            Column {
                                width: parent.width; visible: page.qualityExpanded
                                Repeater {
                                    model: [qsTr("Экономия — 240p, 15 кадров/с"), qsTr("Баланс — 480p, 30 кадров/с"), qsTr("Высокое — 720p, 30 кадров/с")]
                                    delegate: BackgroundItem {
                                        width: parent.width; height: Math.max(60*page.u, qualityOption.implicitHeight + 24*page.u)
                                        enabled: !appController.inRoom && !appController.busy
                                        Rectangle { anchors.fill: parent; color: index === appController.videoQuality ? "#344b70" : "#222833" }
                                        Text { id: qualityOption; anchors.centerIn: parent; width: parent.width - 32*page.u; text: modelData; color: "white"; font.pixelSize: 18*page.u; wrapMode: Text.Wrap }
                                        onClicked: { appController.videoQuality = index; page.qualityExpanded = false }
                                    }
                                }
                            }
                        }
                        ComboBox { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                            id: cameraChoice; width: parent.width; visible: page.panel === "settings"; label: qsTr("Камера")
                            currentIndex: appController.cameraIndex; enabled: !appController.busy && (!appController.inRoom || appController.cameraControlReady)
                            menu: ContextMenu { Repeater { model: appController.cameraNames; MenuItem { text: modelData } } }
                            onCurrentIndexChanged: appController.setCameraIndex(currentIndex)
                        }
                        ComboBox { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                            id: microphoneChoice; width: parent.width; visible: page.panel === "settings"; label: qsTr("Микрофон")
                            currentIndex: audioInputs.currentIndex; enabled: !appController.busy && (!appController.inRoom || appController.microphoneControlReady)
                            menu: ContextMenu { Repeater { model: audioInputs.inputs; MenuItem { text: modelData.name; onClicked: audioInputs.select(index) } } }
                        }
                        Text {
                            width: parent.width
                            visible: page.panel === "camera" || page.panel === "microphone"
                            text: page.panel === "camera" ? qsTr("Камера") : qsTr("Микрофон")
                            color: "#a9b0bd"; font.pixelSize: 18*page.u
                            height: 36*page.u; verticalAlignment: Text.AlignVCenter
                        }
                        Repeater {
                            model: page.panel === "camera" ? appController.cameraNames : page.panel === "microphone" ? audioInputs.inputs : []
                            delegate: BackgroundItem {
                                width: deviceContent.width; height: 64*page.u
                                property bool selected: index === (page.panel === "camera" ? appController.cameraIndex : audioInputs.currentIndex)
                                enabled: !appController.busy && (!appController.inRoom || (page.panel === "camera" ? appController.cameraControlReady : appController.microphoneControlReady))
                                onClicked: {
                                    if (page.panel === "camera") appController.setCameraIndex(index)
                                    else audioInputs.select(index)
                                }
                                Text {
                                    anchors.left: parent.left; anchors.right: selectedMark.left
                                    anchors.leftMargin: 16*page.u; anchors.rightMargin: 12*page.u
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: typeof modelData === "string" ? modelData : (modelData.name || "")
                                    textFormat: Text.PlainText; elide: Text.ElideRight
                                    color: parent.selected ? "#78a7ff" : "white"
                                    font.pixelSize: 20*page.u
                                }
                                Text {
                                    id: selectedMark
                                    anchors.right: parent.right; anchors.rightMargin: 16*page.u
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 28*page.u; text: parent.selected ? "✓" : ""
                                    color: "#78a7ff"; font.pixelSize: 24*page.u
                                }
                            }
                        }
                    }
                    VerticalScrollDecorator {}
                }
            }

            SilicaFlickable {
                id: entry
                visible: !appController.inRoom
                anchors.fill: parent
                contentHeight: entryContent.height
                VerticalScrollDecorator {}
                Column {
                    id: entryContent
                    width: parent.width
                    Item {
                        width: parent.width
                        height: Math.max(210*page.u, entry.height - joinForm.height)
                        Text { anchors.top: parent.top; anchors.topMargin: 24*page.u; anchors.horizontalCenter: parent.horizontalCenter; text: "Джитти " + Qt.application.version; color: "#b8bdc8"; font.pixelSize: 24*page.u; font.weight: Font.Light }
                        Avatar { width: 156*page.u; height: width; anchors.centerIn: parent; name: appController.savedName; visible: !entryPreview.visible }
                        Image {
                            id: entryPreview; anchors.fill: parent; anchors.margins: 12*page.u
                            visible: appController.cameraPreviewActive && appController.localVideoFrameNumber > 0
                            source: visible ? "image://jitsi-video/local?seq=" + appController.localVideoFrameNumber : ""
                            fillMode: Image.PreserveAspectFit; cache: false
                            mirror: cameraChoice.value.indexOf(qsTr("Фронтальная")) === 0
                        }
                    }
                    Rectangle {
                        id: joinForm
                        width: parent.width; height: form.height + 36*page.u; color: "#181b21"
                        Column {
                            id: form
                            x: 24*page.u; y: 18*page.u; width: parent.width - 48*page.u; spacing: 12*page.u
                            Text { width: parent.width; text: qsTr("Присоединиться к встрече"); color: "white"; font.pixelSize: 24*page.u; font.weight: Font.Medium; horizontalAlignment: Text.AlignHCenter }
                            TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                                id: roomField; width: parent.width; label: qsTr("Комната или ссылка"); placeholderText: qsTr("Комната или ссылка")
                                text: appController.savedRoom; enabled: !appController.busy
                                onTextChanged: if (text.trim().length) errorHighlight = false
                                onActiveFocusChanged: if (!activeFocus) page.applyMeetingLink(false)
                                EnterKey.iconSource: "image://theme/icon-m-enter-next"
                                EnterKey.onClicked: nameField.focus = true
                            }
                            Rectangle {
                                id: roomTabs
                                width: parent.width; height: 58*page.u
                                radius: 10*page.u; color: "#272e39"
                                Row {
                                    anchors.fill: parent
                                    Repeater {
                                        model: [{key: "favorites", title: qsTr("Избранное")}, {key: "recent", title: qsTr("Недавние")}]
                                        delegate: BackgroundItem {
                                            width: roomTabs.width/2; height: roomTabs.height
                                            enabled: !appController.busy
                                            Accessible.role: Accessible.PageTab
                                            Accessible.name: modelData.title
                                            onClicked: { page.roomList = modelData.key; Qt.inputMethod.hide() }
                                            Text {
                                                anchors.centerIn: parent
                                                text: modelData.title; font.pixelSize: 20*page.u
                                                font.weight: page.roomList === modelData.key ? Font.DemiBold : Font.Normal
                                                color: page.roomList === modelData.key ? "#78a7ff" : "#a9b0bd"
                                            }
                                        }
                                    }
                                }
                                Rectangle {
                                    anchors.bottom: parent.bottom
                                    width: parent.width/2 - 24*page.u; height: 3*page.u
                                    x: (page.roomList === "recent" ? parent.width/2 : 0) + 12*page.u
                                    radius: height/2; color: "#78a7ff"
                                    Behavior on x { NumberAnimation { duration: 160; easing.type: Easing.InOutQuad } }
                                }
                            }
                            Column {
                                id: savedRooms; width: parent.width; spacing: 8*page.u
                                property var rooms: {
                                    var entries=appController.roomHistory, result=[]
                                    for(var i=0;i<entries.length;i++)
                                        if(page.roomList === "favorites" ? entries[i].favorite : entries[i].visited > 0 && !entries[i].favorite) result.push(entries[i])
                                    if(page.roomList === "recent") result.sort(function(a,b) { return b.visited-a.visited })
                                    return result.slice(0,5)
                                }
                                Rectangle {
                                    width: parent.width; height: roomRows.height + 16*page.u; color: "#272e39"; radius: 10*page.u
                                    Column {
                                        id: roomRows; x: 8*page.u; y: 8*page.u; width: parent.width-16*page.u; spacing: 0
                                        Repeater {
                                            model: savedRooms.rooms
                                            delegate: Item {
                                                width: roomRows.width; height: 54*page.u
                                                BackgroundItem {
                                                    anchors.fill: parent; enabled: !appController.busy
                                                    Accessible.name: modelData.room
                                                    onClicked: { roomField.text = modelData.room; serverField.text = modelData.server; page.hideEntryKeyboard() }
                                                }
                                                Row {
                                                    anchors.left: parent.left; anchors.leftMargin: 10*page.u
                                                    anchors.right: favoriteRoom.left; anchors.rightMargin: 6*page.u
                                                    anchors.verticalCenter: parent.verticalCenter; spacing: 8*page.u
                                                    Text {
                                                        width: Math.min(implicitWidth, parent.width * 0.58)
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: modelData.room; textFormat: Text.PlainText; elide: Text.ElideRight
                                                        color: "white"; font.pixelSize: 18*page.u
                                                    }
                                                    Text {
                                                        width: Math.max(0, parent.width - parent.children[0].width - parent.spacing)
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        text: modelData.server.replace(/^https?:\/\//, "").replace(/\/$/, "")
                                                        textFormat: Text.PlainText; elide: Text.ElideRight
                                                        color: "#a9b0bd"; font.pixelSize: 13*page.u
                                                    }
                                                }
                                                BackgroundItem {
                                                    id: favoriteRoom; anchors.right: deleteRoom.left; height: parent.height; width: 48*page.u
                                                    enabled: !appController.busy
                                                    Accessible.name: modelData.favorite ? qsTr("Убрать из избранного") : qsTr("Добавить в избранное")
                                                    onClicked: appController.toggleFavorite(modelData.server, modelData.room)
                                                    Text { anchors.centerIn: parent; text: modelData.favorite ? "★" : "☆"; color: modelData.favorite ? "#ffca66" : "#a9b0bd"; font.pixelSize: 26*page.u }
                                                }
                                                BackgroundItem {
                                                    id: deleteRoom; anchors.right: parent.right; height: parent.height; width: 48*page.u
                                                    enabled: !appController.busy
                                                    Accessible.name: qsTr("Удалить комнату %1").arg(modelData.room)
                                                    onClicked: appController.removeRoom(modelData.server, modelData.room)
                                                    Text { anchors.centerIn: parent; text: "×"; color: "#a9b0bd"; font.pixelSize: 28*page.u }
                                                }
                                                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: page.u; color: "#394352"; visible: index < savedRooms.rooms.length - 1 }
                                            }
                                        }
                                        Text { visible: savedRooms.rooms.length === 0; text: page.roomList === "favorites" ? qsTr("Нет избранных комнат") : qsTr("Нет недавних комнат"); color: "#a9b0bd"; font.pixelSize: 16*page.u }
                                    }
                                }
                            }
                            TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                                id: nameField; width: parent.width; label: qsTr("Ваше имя"); placeholderText: qsTr("Отображаемое имя")
                                property bool nameEditing: false
                                function finishNameEditing() {
                                    if (!nameEditing) return
                                    nameEditing = false
                                    appController.saveDisplayName(text)
                                    appController.flushDisplayName()
                                }
                                text: appController.savedName
                                inputMethodHints: Qt.ImhNoPredictiveText
                                onTextChanged: { if (activeFocus) nameEditing = true }
                                enabled: !appController.busy
                                onActiveFocusChanged: { if (activeFocus) nameEditing = true; else finishNameEditing() }
                                onVisibleChanged: { if (!visible) finishNameEditing() }
                                EnterKey.iconSource: "image://theme/icon-m-enter-accept"
                                EnterKey.onClicked: joinButton.join()
                            }
                            TextSwitch { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                                id: accountLogin; width: parent.width
                                visible: true
                                text: qsTr("Войти по логину и паролю"); enabled: !appController.busy || appController.waitingForOrganizer
                            }
                            TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                                id: accountName; width: parent.width
                                visible: accountLogin.checked
                                label: qsTr("Логин"); placeholderText: qsTr("Логин или user@domain")
                                inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                                enabled: !appController.busy || appController.waitingForOrganizer
                            }
                            PasswordField {
                                id: accountPassword; width: parent.width
                                visible: accountLogin.checked
                                label: qsTr("Пароль"); showEchoModeToggle: true
                                inputMethodHints: Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase
                                enabled: !appController.busy || appController.waitingForOrganizer
                            }
                            Text { width: parent.width; visible: appController.busy || appController.canRetry; text: appController.status; color: "#a9b0bd"; font.pixelSize: 15*page.u; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter }
                            Rectangle {
                                id: joinButton
                                width: parent.width; height: 54*page.u; radius: 10*page.u
                                color: appController.busy && !appController.waitingForOrganizer ? "#284366" : "#246bfe"
                                function join() {
                                    if (appController.busy && !appController.waitingForOrganizer) return
                                    if (!page.applyMeetingLink(true)) return
                                    profileNameField.finishNameEditing()
                                    nameField.finishNameEditing()
                                    if (!roomField.text.trim().length) {
                                        roomField.errorHighlight = true
                                        roomField.focus = true
                                        page.notify(qsTr("Введите название комнаты или выберите её из списка"))
                                        return
                                    }
                                    if (!nameField.text.trim().length) {
                                        nameField.focus = true
                                        page.notify(qsTr("Введите отображаемое имя"))
                                        return
                                    }
                                    if (accountLogin.checked && (!accountName.text.trim().length || !accountPassword.text.length)) {
                                        page.notify(qsTr("Введите логин и пароль"))
                                        accountName.focus = !accountName.text.trim().length
                                        accountPassword.focus = !!accountName.text.trim().length
                                        return
                                    }
                                    if (appController.waitingForOrganizer) appController.cancel()
                                    page.hideEntryKeyboard()
                                    appController.connectToRoom(serverField.text, roomField.text, nameField.text,
                                                                true, page.joinMicrophone, true, page.joinCamera,
                                                                accountLogin.checked ? accountName.text : "",
                                                                accountLogin.checked ? accountPassword.text : "")
                                }
                                Text { anchors.centerIn: parent; text: appController.waitingForOrganizer ? (accountLogin.checked ? qsTr("Войти и начать встречу") : qsTr("Ожидаем организатора")) : appController.busy ? qsTr("Подключение…") : appController.canRetry ? qsTr("Повторить подключение") : qsTr("Присоединиться к встрече"); color: "white"; font.pixelSize: 20*page.u; font.weight: Font.Medium }
                                MouseArea { anchors.fill: parent; enabled: !appController.busy || (appController.waitingForOrganizer && accountLogin.checked); onClicked: joinButton.join() }
                            }
                            Row {
                                anchors.horizontalCenter: parent.horizontalCenter; spacing: 12*page.u
                                CallButton { width: 64*page.u; height: width; iconSize: 22*page.u; icon: "mic"; label: qsTr("Микрофон"); active: page.joinMicrophone; crossed: !active; enabled: !appController.busy; onClicked: page.joinMicrophone = !page.joinMicrophone; onHeld: page.togglePanel("microphone") }
                                CallButton { width: 64*page.u; height: width; iconSize: 22*page.u; icon: "camera"; label: qsTr("Камера"); active: page.joinCamera; crossed: !active; enabled: !appController.busy; onClicked: page.joinCamera = !page.joinCamera; onHeld: page.togglePanel("camera") }
                                CallButton { width: 64*page.u; height: width; iconSize: 22*page.u; icon: "settings"; label: qsTr("Настройки"); active: page.panel === "settings"; enabled: !appController.busy; onClicked: page.togglePanel("settings"); onHeld: page.togglePanel("settings") }

                            }
                            Button { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; anchors.horizontalCenter: parent.horizontalCenter; visible: appController.busy; text: qsTr("Отменить"); onClicked: appController.cancel() }
                        }
                    }
                }
            }

            Item {
                id: room
                visible: appController.inRoom
                anchors.fill: parent
                Item {
                    id: stage
                    anchors.top: parent.top; anchors.topMargin: topBar.height; anchors.bottom: parent.bottom; anchors.bottomMargin: toolbar.bottomInset; anchors.left: parent.left; anchors.leftMargin: toolbar.sideInset
                    anchors.right: page.panel === "participants" ? participantsPanel.left : page.panel === "chat" && page.landscape ? chatPanel.left : parent.right
                    clip: true
                    Rectangle { anchors.fill: parent; color: page.conferenceBackground }
                    Item {
                        anchors.fill: parent
                        visible: !page.tileView
                    Avatar { anchors.centerIn: parent; width: Math.min(parent.width*0.5, parent.height*0.45); height: width; name: page.stageName; imageSource: page.avatarFor(page.stageSource, page.selectedParticipant); visible: !stageImage.visible }
                    Flickable {
                        id: videoViewport
                        anchors.fill: parent; clip: true
                        property real zoom: 1
                        contentWidth: width * zoom; contentHeight: height * zoom
                        interactive: zoom > 1; boundsBehavior: Flickable.StopAtBounds
                        function magnify(value, anchorX, anchorY) {
                            if (anchorX === undefined) anchorX = width/2
                            if (anchorY === undefined) anchorY = height/2
                            var next = Math.max(1, Math.min(5, value))
                            var cx = (contentX + anchorX) / zoom
                            var cy = (contentY + anchorY) / zoom
                            zoom = next
                            contentX = Math.max(0, Math.min(contentWidth-width, cx*zoom-anchorX))
                            contentY = Math.max(0, Math.min(contentHeight-height, cy*zoom-anchorY))
                            returnToBounds()
                        }
                        Connections { target: page; onStageSourceChanged: videoViewport.magnify(1) }
                        Image {
                            id: stageImage; width: videoViewport.contentWidth; height: videoViewport.contentHeight
                            visible: !page.tileView && page.stageSource.length > 0
                            source: visible ? "image://jitsi-video/" + page.stageSource + "?seq=" + (page.stageSource === "local" ? appController.localVideoFrameNumber : appController.videoFrameNumber) : ""
                            cache: false; fillMode: Image.PreserveAspectFit
                            mirror: page.stageSource === "local" && !appController.screenSharing && cameraChoice.value.indexOf(qsTr("Фронтальная")) === 0
                            PinchArea {
                                anchors.fill: parent
                                enabled: true
                                property real initialZoom: 1
                                onPinchStarted: { initialZoom = videoViewport.zoom; videoViewport.interactive = false }
                                onPinchUpdated: {
                                    var center = mapToItem(videoViewport, pinch.center.x, pinch.center.y)
                                    videoViewport.magnify(initialZoom * pinch.scale, center.x, center.y)
                                }
                                onPinchFinished: { videoViewport.interactive = Qt.binding(function() { return videoViewport.zoom > 1 }); videoViewport.returnToBounds() }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: page.handleStageClick()
                                    onDoubleClicked: videoViewport.magnify(1)
                                }
                            }
                        }
                    }
                    MouseArea {
                        anchors.fill: parent; visible: !stageImage.visible
                        onClicked: page.handleStageClick()
                    }
                    Rectangle {
                        anchors.bottom: parent.bottom; anchors.bottomMargin: 22*page.u; anchors.horizontalCenter: parent.horizontalCenter
                        width: Math.min(parent.width - 32*page.u, stageCaption.implicitWidth + 32*page.u); height: 42*page.u; radius: 8*page.u; color: "#c0181b21"
                        Text { id: stageCaption; width: parent.width-24*page.u; anchors.centerIn: parent; text: page.stageName; color: "white"; font.pixelSize: 19*page.u; elide: Text.ElideRight; horizontalAlignment: Text.AlignHCenter }
                    }
                    VideoTile {
                        visible: !page.tileView && (appController.cameraEnabled || appController.screenSharing) && appController.localVideoFrameNumber > 0 && page.stageSource !== "local"
                        anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 16*page.u
                        width: Math.min(128*page.u, parent.width*0.3); height: width*1.3
                        title: qsTr("Вы"); sourceKey: visible ? "local" : ""; sequence: appController.localVideoFrameNumber
                        mirrored: !appController.screenSharing && cameraChoice.value.indexOf(qsTr("Фронтальная")) === 0
                        onClicked: {
                            var participants = appController.participantDetails
                            for (var i=0;i<participants.length;i++) if (participants[i].own) page.selectParticipant(participants[i])
                        }
                    }
                    }
                    SilicaFlickable {
                        id: overview
                        anchors.fill: parent; anchors.margins: 12*page.u
                        visible: page.tileView
                        clip: true; contentHeight: overviewGrid.height
                        property int columns: Math.max(1, Math.min(page.overviewTiles.length,
                            page.landscape ? 4 : 2, Math.ceil(Math.sqrt(page.overviewTiles.length * width / Math.max(1, height)))))
                        property int rows: Math.ceil(page.overviewTiles.length / columns)
                        property real tileWidth: Math.max(1, (width - (columns-1)*overviewGrid.spacing) / columns)
                        property real tileHeight: Math.max(110*page.u, Math.min(tileWidth*0.75,
                            (height - Math.max(0, rows-1)*overviewGrid.spacing) / Math.max(1, rows)))
                        VerticalScrollDecorator {}
                        Grid {
                            id: overviewGrid
                            width: parent.width; columns: overview.columns; spacing: 12*page.u
                            Repeater {
                                model: page.overviewTiles
                                delegate: VideoTile {
                                    width: overview.tileWidth; height: overview.tileHeight
                                    sourceKey: overview.visible ? modelData.source : ""
                                    sequence: sourceKey === "local" ? appController.localVideoFrameNumber : appController.videoFrameNumber
                                    title: modelData.title + (modelData.participant && modelData.participant.own ? qsTr(" · Вы") : "")
                                    avatarUrl: modelData.avatar
                                    mirrored: sourceKey === "local" && !appController.screenSharing && cameraChoice.value.indexOf(qsTr("Фронтальная")) === 0
                                    onClicked: {
                                        if (modelData.source === "local" && modelData.participant) page.selectParticipant(modelData.participant)
                                        else if (modelData.source.length) page.selectVideo(modelData.source)
                                        else if (modelData.participant) page.selectParticipant(modelData.participant)
                                    }
                                    Rectangle {
                                        anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 8*page.u
                                        width: tileStatus.width + 12*page.u; height: tileStatus.height + 10*page.u
                                        radius: 6*page.u; color: "#b0181b21"
                                        visible: !!modelData.participant
                                        Row {
                                            id: tileStatus; anchors.centerIn: parent; spacing: 8*page.u
                                            CallIcon { width: 22*page.u; height: width; name: "mic"; crossed: !!(modelData.participant && modelData.participant.microphoneMuted); ink: crossed ? "#ff7185" : "white" }
                                            CallIcon { width: 22*page.u; height: width; name: "camera"; crossed: !!(modelData.participant && modelData.participant.cameraMuted); ink: crossed ? "#ff7185" : "white" }
                                            CallIcon { width: 22*page.u; height: width; name: "hand"; visible: !!(modelData.participant && modelData.participant.handRaised); ink: "#ffca66" }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    id: participantsPanel
                    visible: page.panel === "participants"; anchors.top: parent.top; anchors.topMargin: topBar.height; anchors.bottom: parent.bottom; anchors.bottomMargin: toolbar.bottomInset; anchors.right: parent.right
                    width: Math.min(parent.width*0.42, 260*page.u); color: "#191d24"
                    SilicaFlickable {
                        anchors.fill: parent; anchors.margins: 10*page.u; contentHeight: participantColumn.height; clip: true
                        VerticalScrollDecorator {}
                        Column {
                            id: participantColumn; width: parent.width; spacing: 10*page.u
                            Text { width: parent.width; text: qsTr("Участники · %1").arg(appController.participantDetails.length); color: "#a9b0bd"; font.pixelSize: 14*page.u; elide: Text.ElideRight }
                            Repeater {
                                model: appController.participantDetails
                                delegate: Rectangle {
                                    width: participantColumn.width; height: 142*page.u; radius: 10*page.u; color: "#272c35"
                                    border.color: "#4b8cff"; border.width: page.selectedParticipant === modelData.id ? 2 : 0
                                    Avatar { width: 62*page.u; height: width; anchors.horizontalCenter: parent.horizontalCenter; y: 14*page.u; name: modelData.name; imageSource: modelData.avatarUrl || "" }
                                    Row {
                                        anchors.horizontalCenter: parent.horizontalCenter; y: 82*page.u; spacing: 10*page.u
                                        CallIcon { width: 23*page.u; height: width; name: "mic"; crossed: !!modelData.microphoneMuted; ink: modelData.microphoneMuted ? "#ff7185" : "white" }
                                        CallIcon { width: 23*page.u; height: width; name: "camera"; crossed: !!modelData.cameraMuted; ink: modelData.cameraMuted ? "#ff7185" : "white" }
                                        CallIcon { width: 17*page.u; height: width; name: "hand"; visible: modelData.handRaised === true; ink: "#ffca66" }
                                    }
                                    Text { anchors.left: parent.left; anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 10*page.u; text: modelData.name + (modelData.own ? qsTr(" · Вы") : ""); color: "white"; font.pixelSize: 15*page.u; elide: Text.ElideRight }
                                    MouseArea { anchors.fill: parent; onClicked: page.selectParticipant(modelData) }
                                }
                            }
                            Text { width: parent.width; visible: appController.remoteVideoSources.length > 0; text: qsTr("Видеопотоки"); color: "#a9b0bd"; font.pixelSize: 14*page.u }
                            Repeater {
                                model: appController.remoteVideoSources
                                delegate: VideoTile {
                                    width: participantColumn.width; height: 132*page.u; sourceKey: modelData
                                    avatarUrl: page.avatarFor(modelData, "")
                                    sequence: appController.videoFrameNumber; title: appController.remoteVideoNames[modelData] || qsTr("Участник")
                                    selected: page.stageSource === modelData; onClicked: page.selectVideo(modelData)
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    id: toolbar
                    visible: page.controlsVisible
                    anchors.left: parent.left; anchors.bottom: parent.bottom
                    anchors.top: page.landscape ? parent.top : undefined
                    anchors.topMargin: page.landscape ? topBar.height : 0
                    width: page.landscape ? 92*page.u : parent.width
                    height: page.landscape ? parent.height - topBar.height : (visible ? 114*page.u : 0)
                    property real bottomInset: !page.landscape && visible ? height : 0
                    property real sideInset: page.landscape && visible ? width : 0
                    property real buttonSize: page.landscape
                        ? Math.min(72*page.u, (height - 24*page.u - 5*8*page.u)/6)
                        : Math.min(84*page.u, (width - 32*page.u - 5*8*page.u)/6)
                    color: page.conferenceBackground
                    Grid {
                        anchors.centerIn: parent; columns: page.landscape ? 1 : 6
                        spacing: page.landscape ? 8*page.u : Math.max(8*page.u, (toolbar.width - 6*toolbar.buttonSize - 32*page.u)/5)
                        CallButton { width: toolbar.buttonSize; height: width; iconSize: Math.min(27*page.u, toolbar.buttonSize/3); icon: "mic"; label: appController.microphoneEnabled ? qsTr("Выключить микрофон") : qsTr("Включить микрофон"); crossed: !appController.microphoneEnabled; active: appController.microphoneEnabled; enabled: appController.microphoneControlReady; onClicked: appController.toggleMicrophone(); onHeld: page.togglePanel("microphone") }
                        CallButton { width: toolbar.buttonSize; height: width; iconSize: Math.min(27*page.u, toolbar.buttonSize/3); icon: "camera"; label: appController.cameraEnabled ? qsTr("Выключить камеру") : qsTr("Включить камеру"); crossed: !appController.cameraEnabled; active: appController.cameraEnabled; enabled: appController.cameraControlReady; onClicked: appController.toggleCamera(); onHeld: page.togglePanel("camera") }
                        CallButton { width: toolbar.buttonSize; height: width; iconSize: Math.min(27*page.u, toolbar.buttonSize/3); icon: "chat"; label: qsTr("Чат"); badge: appController.unreadMessages; badgeScale: page.u; active: page.panel === "chat"; onClicked: page.togglePanel("chat"); onHeld: page.notify(label) }
                        CallButton { width: toolbar.buttonSize; height: width; iconSize: Math.min(27*page.u, toolbar.buttonSize/3); icon: "hand"; label: appController.handRaised ? qsTr("Опустить руку") : qsTr("Поднять руку"); active: appController.handRaised; accent: "#967032"; onClicked: appController.toggleHand(); onHeld: page.notify(label) }
                        CallButton { width: toolbar.buttonSize; height: width; iconSize: Math.min(27*page.u, toolbar.buttonSize/3); icon: "smile"; label: qsTr("Реакции"); active: page.panel === "reactions"; onClicked: page.togglePanel("reactions"); onHeld: page.notify(label) }
                        CallButton { width: toolbar.buttonSize; height: width; iconSize: Math.min(27*page.u, toolbar.buttonSize/3); icon: "leave"; label: qsTr("Выйти из конференции"); active: true; accent: "#d72442"; onClicked: appController.leaveRoom(); onHeld: page.notify(label) }
                    }
                }
                Rectangle {
                    id: reactionsPanel
                    visible: page.panel === "reactions"; anchors.bottom: parent.bottom; anchors.bottomMargin: toolbar.bottomInset; x: toolbar.sideInset; width: parent.width - toolbar.sideInset; height: 108*page.u; color: "#242a34"
                    Column {
                        anchors.centerIn: parent; spacing: 8*page.u
                        Text { anchors.horizontalCenter: parent.horizontalCenter; text: appController.reactionsAvailable ? qsTr("Реакции") : qsTr("Подключаем реакции…"); color: "#a9b0bd"; font.pixelSize: 14*page.u }
                        Row {
                            spacing: 10*page.u
                            Repeater {
                                model: [{key:"like",label:"Нравится"},{key:"clap",label:"Аплодисменты"},{key:"laugh",label:"Смех"},{key:"surprised",label:"Удивление"},{key:"boo",label:"Грусть"},{key:"silence",label:"Без слов"},{key:"love",label:"Сердце"}]
                                delegate: Rectangle {
                                    width: 52*page.u; height: width; radius: 12*page.u; color: "#343c49"; opacity: appController.reactionsAvailable ? 1 : 0.4
                                    ReactionIcon { anchors.centerIn: parent; width: 48*page.u; height: width; reactionKey: modelData.key; animated: reactionPointer.pressed }
                                    MouseArea { id: reactionPointer; anchors.fill: parent; enabled: appController.reactionsAvailable; onClicked: page.react(modelData.key); onPressAndHold: page.notify(modelData.label) }
                                }
                            }
                        }
                    }
                }
                Rectangle {
                    id: chatPanel
                    visible: page.panel === "chat"; anchors.top: parent.top; anchors.topMargin: topBar.height; anchors.bottom: parent.bottom; anchors.bottomMargin: toolbar.bottomInset; anchors.right: parent.right
                    width: page.landscape ? Math.min(parent.width*0.45, 500*page.u) : parent.width; color: "#1c212a"
                    Rectangle {
                        id: chatHeader; width: parent.width; height: 84*page.u; color: "#272e39"
                        Row {
                            x: 12*page.u; anchors.verticalCenter: parent.verticalCenter; spacing: 8*page.u
                            Repeater {
                                model: [{key:"chat",name:qsTr("Чат")},{key:"polls",name:qsTr("Опросы")}]
                                delegate: Rectangle {
                                    width: (chatHeader.width - 99*page.u)/2; height: 64*page.u; radius: 8*page.u
                                    color: page.chatTab === modelData.key ? "#246bfe" : "#343c49"
                                    Text { anchors.centerIn: parent; text: modelData.name + ((modelData.key === "polls" ? appController.unreadPolls : appController.unreadMessages) > 0 ? " · " + (modelData.key === "polls" ? appController.unreadPolls : appController.unreadMessages) : ""); color: "white"; font.pixelSize: 20*page.u }
                                    MouseArea { anchors.fill: parent; onClicked: { page.chatTab = modelData.key; Qt.inputMethod.hide() } }
                                }
                            }
                        }
                        CallButton { anchors.right: parent.right; anchors.rightMargin: 10*page.u; anchors.verticalCenter: parent.verticalCenter; width: 63*page.u; height: width; iconSize: 20*page.u; icon: "close"; label: qsTr("Закрыть чат"); onClicked: page.panel = "" }
                    }
                    SilicaListView {
                        id: chatList; visible: page.chatTab === "chat"; anchors.top: chatHeader.bottom; anchors.bottom: composer.top; width: parent.width; clip: true; spacing: 10*page.u
                        model: appController.chatMessages
                        VerticalScrollDecorator {}
                        header: Item { width: chatList.width; height: 12*page.u }
                        footer: Item { width: chatList.width; height: 12*page.u }
                        delegate: Item {
                            width: chatList.width; height: bubble.height
                            Rectangle {
                                id: bubble; width: parent.width*0.85; height: messageColumn.height + 22*page.u
                                x: modelData.own ? parent.width - width - 12*page.u : 12*page.u
                                radius: 12*page.u; color: modelData.own ? "#204d86" : "#2c3441"
                                Column {
                                    id: messageColumn; x: 12*page.u; y: 11*page.u; width: parent.width-24*page.u; spacing: 6*page.u
                                    Text { width: parent.width; text: modelData.name + " · " + modelData.time; color: "#b3cced"; font.pixelSize: 13*page.u; elide: Text.ElideRight; textFormat: Text.PlainText }
                                    Text {
                                        width: parent.width
                                        text: ChatLinks.format(modelData.text)
                                        color: "white"; linkColor: "#7cc6ff"
                                        font.pixelSize: 18*page.u; wrapMode: Text.Wrap
                                        textFormat: Text.StyledText
                                        onLinkActivated: {
                                            if (!Qt.openUrlExternally(link)) page.notify(qsTr("Не удалось открыть ссылку"))
                                        }
                                    }
                                }
                            }
                        }
                        Label { anchors.centerIn: parent; visible: appController.chatMessages.length === 0; text: qsTr("Начните разговор"); color: "#a9b0bd" }
                        Connections { target: appController; onChatChanged: if (page.panel === "chat") chatList.positionViewAtEnd() }
                        onVisibleChanged: if (visible) positionViewAtEnd()
                    }
                    SilicaFlickable {
                        visible: page.chatTab === "polls"; anchors.top: chatHeader.bottom; anchors.bottom: parent.bottom
                        width: parent.width; contentHeight: pollColumn.height + 32*page.u; clip: true
                        VerticalScrollDecorator {}
                        Column {
                            id: pollColumn; x: 16*page.u; y: 16*page.u; width: parent.width - 32*page.u; spacing: 16*page.u
                            Button { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; width: parent.width; text: page.creatingPoll ? qsTr("Отменить создание") : qsTr("Новый опрос"); onClicked: { page.creatingPoll = !page.creatingPoll; Qt.inputMethod.hide() } }
                            Column {
                                width: parent.width; visible: page.creatingPoll; spacing: 8*page.u
                                TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; id: pollQuestion; width: parent.width; label: qsTr("Вопрос"); placeholderText: qsTr("Что обсудим?"); maximumLength: 500 }
                                Repeater {
                                    id: pollOptions; model: page.pollOptionCount
                                    delegate: TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; width: pollColumn.width; label: qsTr("Вариант %1").arg(index+1); maximumLength: 200 }
                                }
                                Row {
                                    width: parent.width; spacing: 8*page.u
                                    Button { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; width: (parent.width-8*page.u)/2; text: qsTr("Добавить"); enabled: page.pollOptionCount < 32; onClicked: page.pollOptionCount++ }
                                    Button { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor; width: (parent.width-8*page.u)/2; text: qsTr("Убрать"); enabled: page.pollOptionCount > 2; onClicked: page.pollOptionCount-- }
                                }
                                Button { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                                    width: parent.width; text: qsTr("Опубликовать опрос")
                                    onClicked: {
                                        var answers = []
                                        for (var i=0; i<pollOptions.count; i++) answers.push(pollOptions.itemAt(i).text)
                                        if (!appController.createPoll(pollQuestion.text, answers)) { page.notify(qsTr("Введите вопрос и от 2 до 32 вариантов")); return }
                                        pollQuestion.text = ""
                                        for (var j=0; j<pollOptions.count; j++) pollOptions.itemAt(j).text = ""
                                        page.creatingPoll = false; page.pollOptionCount = 2; page.focus = true; Qt.inputMethod.hide()
                                    }
                                }
                            }
                            Text { visible: !appController.polls.length; width: parent.width; text: qsTr("Опросов пока нет"); color: "#a9b0bd"; font.pixelSize: 20*page.u; horizontalAlignment: Text.AlignHCenter }
                            Repeater {
                                model: appController.polls
                                delegate: Rectangle {
                                    id: pollCard; width: pollColumn.width; height: pollBody.height + 28*page.u; radius: 12*page.u; color: "#2c3441"
                                    property var pollData: modelData
                                    property var selection: page.pollSelections[pollData.id] || pollData.answers.map(function(answer) { return answer.selected })
                                    Column {
                                        id: pollBody; x: 14*page.u; y: 14*page.u; width: parent.width - 28*page.u; spacing: 10*page.u
                                        Text { width: parent.width; text: pollCard.pollData.question; textFormat: Text.PlainText; wrapMode: Text.Wrap; font.pixelSize: 22*page.u; color: "white" }
                                        Text { width: parent.width; text: pollCard.pollData.creatorName; textFormat: Text.PlainText; elide: Text.ElideRight; font.pixelSize: 15*page.u; color: "#a9b0bd" }
                                        Repeater {
                                            model: pollCard.pollData.answers
                                            delegate: Rectangle {
                                                width: pollBody.width; height: Math.max(64*page.u, optionText.implicitHeight + 24*page.u); radius: 8*page.u
                                                color: pollCard.selection[index] ? "#204d86" : "#394352"
                                                Accessible.role: Accessible.CheckBox; Accessible.name: modelData.name
                                                Text { x: 12*page.u; anchors.verticalCenter: parent.verticalCenter; text: pollCard.selection[index] ? "☑" : "☐"; color: "white"; font.pixelSize: 24*page.u }
                                                Text { id: optionText; x: 46*page.u; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 90*page.u; text: modelData.name; textFormat: Text.PlainText; wrapMode: Text.Wrap; color: "white"; font.pixelSize: 19*page.u }
                                                Text { anchors.right: parent.right; anchors.rightMargin: 12*page.u; anchors.verticalCenter: parent.verticalCenter; text: modelData.count; color: "#a9b0bd"; font.pixelSize: 17*page.u }
                                                MouseArea { anchors.fill: parent; onClicked: page.setPollChoice(pollCard.pollData.id, index, pollCard.selection) }
                                            }
                                        }
                                        Text { text: qsTr("Проголосовало: %1").arg(pollCard.pollData.voterCount); color: "#a9b0bd"; font.pixelSize: 15*page.u }
                                        Button { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                                            width: parent.width; text: pollCard.pollData.voted ? qsTr("Изменить голос") : qsTr("Голосовать")
                                            enabled: pollCard.pollData.voted || pollCard.selection.some(function(value) { return value })
                                            onClicked: {
                                                var id = pollCard.pollData.id, choices = pollCard.selection.slice()
                                                var owner = page, controller = appController
                                                owner.clearPollChoice(id)
                                                if (!controller.votePoll(id, choices)) owner.notify(qsTr("Не удалось отправить голос"))
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Rectangle {
                        id: composer; visible: page.chatTab === "chat"; anchors.bottom: parent.bottom; width: parent.width; height: chatInput.height; color: "#272e39"
                        TextField { palette.colorScheme: page.palette.colorScheme; palette.primaryColor: page.palette.primaryColor; palette.secondaryColor: page.palette.secondaryColor;
                            id: chatInput; width: parent.width - 96*page.u; placeholderText: qsTr("Сообщение…"); label: ""; maximumLength: 4000
                            function send() {
                                if (!text.trim().length) return
                                if (appController.sendChatMessage(text)) text = ""
                                else page.notify(qsTr("Не удалось отправить сообщение"))
                            }
                            EnterKey.iconSource: "image://theme/icon-m-enter-accept"; EnterKey.onClicked: send()
                        }
                        CallButton { anchors.right: parent.right; anchors.rightMargin: 12*page.u; anchors.verticalCenter: parent.verticalCenter; width: 72*page.u; height: width; iconSize: 23*page.u; icon: "send"; label: qsTr("Отправить"); active: true; enabled: chatInput.text.trim().length > 0; onClicked: chatInput.send() }
                    }
                }
                ReactionToast {
                    id: reactionToast
                    onStarted: appController.playReactionSound(key)
                    anchors.fill: parent
                    anchors.leftMargin: toolbar.sideInset
                    anchors.bottomMargin: toolbar.bottomInset + 22*page.u
                    unit: page.u
                    z: 10
                }
            }
            Rectangle {
                visible: page.toast.length > 0; z: 20; anchors.horizontalCenter: parent.horizontalCenter; anchors.bottom: parent.bottom; anchors.bottomMargin: 108*page.u
                width: Math.min(parent.width - 32*page.u, toastLabel.implicitWidth + 32*page.u); height: toastLabel.implicitHeight + 24*page.u; radius: 12*page.u; color: "#ee394353"
                Text { id: toastLabel; width: parent.width - 24*page.u; anchors.centerIn: parent; text: page.toast; font.pixelSize: 17*page.u; color: "white"; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter }
            }
        }
    }
}
