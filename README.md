# Xiaomi Camera Viewer Plus

**在 Windows 電腦上監看小米智慧攝影機，加上舊款 TUTK 攝影機與跨地區裝置支援。**  
A native Windows viewer for Xiaomi smart cameras, extended with older TUTK cameras and devices from several regions.

[繁體中文](#繁體中文) · [English](#english) · [問題回報 / Issues](https://github.com/smanlin/xiaomi-camera-viewer-plus/issues)

![Multi-camera view](docs/screenshot.jpg)

本專案以 [小米攝影機台灣雙語版](https://github.com/SolorTian/xiaomi-camera-viewer-tw) 為基礎（其上游為 [Xiaomi Camera Viewer](https://github.com/lubos-hnanicek/xiaomi-camera-viewer)），另行維護。  
Based on the [Taiwan bilingual edition](https://github.com/SolorTian/xiaomi-camera-viewer-tw) of [Xiaomi Camera Viewer](https://github.com/lubos-hnanicek/xiaomi-camera-viewer), maintained separately.

## 繁體中文

### 與台灣雙語版的差異

- **米家智慧攝影機（mijia.camera.v1）**：舊韌體（實測 3.5.8_0188）沒有 MISS，改走 TUTK。支援即時影音、攝影機設定（經 miio）、記憶卡容量／格式化／退出、移動偵測與警報推播開關，以及記憶卡回放。回放透過 TUTK RDT 讀取相機的片段索引，片段時間精確，可在片段內定位、暫停及 1x／4x／16x 倍速；事件標示取自米家雲端的看家紀錄。
- **雲台版 2K Pro（chuangmi.camera.021a04）**：記憶卡回放、片段內任意秒數定位、暫停、倍速、事件類型與跳至事件，以及雲台控制。
- **記憶卡回放時間軸**：時間軸下方標出時間刻度；滑鼠滾輪或 Ctrl+滾輪以游標為中心縮放，放大後 Shift+滾輪左右移動，按右鍵回到整天。
- **跨地區裝置**：同一個小米帳號的裝置可能分在不同地區（例如在米家切到中國區時加入的裝置）。在「攝影機」頁勾選「同時列出這些地區的攝影機」即可一起管理，串流、回放、設定與雲端事件都會送到該裝置所屬地區的伺服器。
- **鹿客智能鎖 V5 Max（loock.lock.fcl201）**：門鎖貓眼攝影機即時監看（H.265 2048x1536，含聲音）。

### 支援機型

| 機型 | 即時監看 | 記憶卡回放 |
| --- | --- | --- |
| CW400 | ✓ | ✓ |
| CW500（雙鏡頭） | ✓ | ✓ |
| C400 | ✓ | ✓ |
| C301 | ✓ | ✓ |
| C701 | ✓ | ✓ |
| CW300（全球版） | ✓ | ✓ |
| C500 Dual | ✓ | — |
| C701 Pro | ✓ | — |
| 雲台版 2K Pro（chuangmi.camera.021a04） | ✓ | ✓ |
| 米家智慧攝影機（mijia.camera.v1） | ✓ | ✓ |
| 鹿客智能鎖 V5 Max（loock.lock.fcl201） | ✓ | — |
| CW700S（廣角＋望遠混合變焦） | ✓ | ✓ |
| IMILAB EC6 Dual Pro（雲台＋固定鏡頭） | ✓ | ✓ |
| IMILAB EC3（chuangmi.camera.025b02） | ✓ | ✓ |
| CW501D | 測試支援 | 依機型 |

> 雲台、變焦、雙鏡頭、音訊與設定選項依機型及韌體而異。C701 Pro 雲台控制目前為實驗性功能。CW500 第二鏡頭回放需等待片段下載。mijia.camera.v1 與鹿客門鎖由維護者以自有設備實測，其他韌體版本未必相容。CW700S 只送一路影像，望遠鏡頭由控制盤的變焦切換（2.8 倍起），直播、1 到 9 倍變焦與記憶卡回放已由兩位使用者實機確認（上游 [#17](https://github.com/lubos-hnanicek/xiaomi-camera-viewer/issues/17)、[#19](https://github.com/lubos-hnanicek/xiaomi-camera-viewer/issues/19)）。IMILAB EC6 Dual Pro 的雲台鏡頭（雲台控制、記憶卡回放、高畫質 2880x1620 與設定）已由使用者實機確認（上游 #19）；固定鏡頭以「Add lens 2」加成第二格，和雲台鏡頭共用連線，記憶卡回放需等待片段下載，畫面（2880x1620）與回放已由同一位使用者實機確認。IMILAB EC3 的記憶卡回放（跳轉、暫停、4x/16x）與設定也已實機確認（上游 #19）；EC3 可左右轉動（不能上下），尚未實機確認。這兩款的事件和米家一樣取自雲端看家記錄，以米家的顏色標出人形、車輛、非機動車與一般移動，EC6 每格只標自己鏡頭的偵測，EC6 的事件標記與兩格同開時的暫停已由使用者實機確認。EC3 較早的事件依米家外掛改從帳號裝置資料讀取（只標一般移動），尚未實機確認。

### 建置與使用

目前沒有預先編譯的版本，請依 [建置說明](docs/build-tw.md) 自行編譯。

1. 執行建置產生的 `XiaomiViewer.exe`。
2. 選擇地區，登入自己的小米帳號，加入要監看的攝影機；其他地區的裝置在「攝影機」頁勾選該地區。
3. 在上方「語言 / Language」選擇繁體中文或 English。

### 使用須知

- 電腦與攝影機須位於同一區域網路／子網路；目前不提供異地遠端監看、雙向語音對講及雲端錄影回放。
- mijia.camera.v1 走 TUTK（UDP）。若 Windows 防火牆的網路設定檔為「公用」，攝影機的回應可能被擋下而連不上，請為 `XiaomiViewer.exe` 新增允許輸入 UDP 的規則。
- mijia.camera.v1 的回放事件來自米家雲端的看家紀錄，只有開啟看家且在時段內上傳的移動才會標示。
- 部分技術訊息保留英文。程式尚未數位簽署。

### 隱私與安全

影像由區域網路傳輸，帳號驗證由小米伺服器處理，登入 Token 以 Windows DPAPI 加密儲存在本機。不會由本專案上傳監控影片。請只使用你有權管理的攝影機；公開回報問題前，請移除帳號、設備識別資料及私人監控畫面。

## English

### What this edition adds

- **Mijia Smart Camera (mijia.camera.v1)**: older firmware (tested on 3.5.8_0188) has no MISS, so it is reached over TUTK. Live video and audio, camera settings (over miio), microSD capacity / format / unmount, motion detection and alert switches, and microSD playback. Playback reads the camera's own clip index over TUTK RDT, so clip times are exact, with in-clip seeking, pause and 1x/4x/16x speed; event marks come from Mi Home's cloud motion records.
- **2K Pro PTZ (chuangmi.camera.021a04)**: microSD playback with in-clip seeking, pause, speed, event types and jump-to-event, plus pan/tilt.
- **microSD playback bar**: time labels under the bar; the wheel or Ctrl+wheel zooms it about the pointer, Shift+wheel moves along it once zoomed in, and a right click shows the whole day.
- **Devices in several regions**: one Xiaomi account can hold devices in different regions (for example a device added while Mi Home was set to China). Tick the extra regions on the Cameras page; streaming, playback, settings and cloud events then go to each device's own region.
- **Loock Smart Lock V5 Max (loock.lock.fcl201)**: live view of the door lock's peephole camera (H.265 2048x1536 with audio).

### Supported cameras

| Model | Live view | microSD playback |
| --- | --- | --- |
| CW400 | ✓ | ✓ |
| CW500 (dual-lens) | ✓ | ✓ |
| C400 | ✓ | ✓ |
| C301 | ✓ | ✓ |
| C701 | ✓ | ✓ |
| CW300 (Global) | ✓ | ✓ |
| C500 Dual | ✓ | — |
| C701 Pro | ✓ | — |
| 2K Pro PTZ (chuangmi.camera.021a04) | ✓ | ✓ |
| Mijia Smart Camera (mijia.camera.v1) | ✓ | ✓ |
| Loock Smart Lock V5 Max (loock.lock.fcl201) | ✓ | — |
| CW700S (wide + telephoto hybrid zoom) | ✓ | ✓ |
| IMILAB EC6 Dual Pro (pan-tilt + fixed lens) | ✓ | ✓ |
| IMILAB EC3 (chuangmi.camera.025b02) | ✓ | ✓ |
| CW501D | Provisional | Model-dependent |

> PTZ, zoom, dual-lens functions, audio and settings vary by model and firmware. C701 Pro PTZ is experimental. CW500 second-lens playback requires a segment download. The mijia.camera.v1 and the Loock lock were tested on the maintainer's own devices; other firmware may differ. The CW700S sends one picture and switches to its telephoto sensor through the pad's zoom (from 2.8x); live view, the 1x to 9x zoom and SD playback have been confirmed by two owners (upstream [#17](https://github.com/lubos-hnanicek/xiaomi-camera-viewer/issues/17), [#19](https://github.com/lubos-hnanicek/xiaomi-camera-viewer/issues/19)). The IMILAB EC6 Dual Pro's pan-tilt lens (pan and tilt, SD playback, 2880x1620 at High and its settings) has been confirmed by an owner (upstream #19); its fixed lens is added as a second tile with Add lens 2, shares the camera session and plays SD clips after a segment download; its picture (2880x1620) and playback were confirmed by the same owner. The IMILAB EC3's SD playback (seeking, pause, 4x/16x) and settings have been confirmed too (upstream #19); the EC3 pans left and right (it does not tilt), not yet confirmed on a camera. For both, detections come from the cloud's alarm event list, as in Mi Home, marked in Mi Home's colours for a person, a vehicle, a non-motor vehicle and plain motion, each EC6 tile showing only its own lens's; the EC6's marks and pausing with both of its tiles open have been confirmed by an owner. The EC3's earlier events are read from the account's device data, as its Mi Home plugin does (plain motion only), not yet confirmed on a camera.

### Build and use

There are no prebuilt packages yet; build from source with the [build instructions](docs/build-tw.md).

1. Run the built `XiaomiViewer.exe`.
2. Pick a region, sign in with your own Xiaomi account and add cameras; tick other regions on the Cameras page for devices that live there.
3. Switch languages using the **Language** menu.

### Notes

- PC and cameras must share a local network/subnet. Direct remote viewing, two-way talkback and cloud recording playback are not available.
- The mijia.camera.v1 uses TUTK over UDP. On a network Windows treats as Public, the firewall can drop the camera's replies; add an inbound UDP allow rule for `XiaomiViewer.exe`.
- Playback events for the mijia.camera.v1 come from Mi Home's cloud motion records, so only motion uploaded while monitoring was on is marked.
- Some technical messages remain in English. The application is unsigned.

### Privacy

Video travels over the local network. Xiaomi handles sign-in and Windows DPAPI protects stored tokens. The project does not upload footage. Use only cameras you are authorized to manage and redact private information before filing issues.

---

## 開發與授權 / Development & License

- 原始碼建置 / Build from source: [Developer instructions](docs/build-tw.md)
- MIT License · [LICENSE](LICENSE) · [Third-party notices](THIRD-PARTY-NOTICES.md)
- 基於 / Based on [Xiaomi Camera Viewer 台灣雙語版](https://github.com/SolorTian/xiaomi-camera-viewer-tw) and [Xiaomi Camera Viewer v0.7.13](https://github.com/lubos-hnanicek/xiaomi-camera-viewer/releases/tag/v0.7.13). 詳細技術文件 / Detailed technical documentation: [Original README](README.upstream.md).
- 小米協定實作源自 / The Xiaomi protocol code is derived from [go2rtc](https://github.com/AlexxIT/go2rtc) (MIT); see [bridge/NOTICE.md](bridge/NOTICE.md).

本專案為非官方開源軟體，與小米公司及鹿客無隸屬或背書關係。  
An independent open-source project, not affiliated with or endorsed by Xiaomi or Loock.
