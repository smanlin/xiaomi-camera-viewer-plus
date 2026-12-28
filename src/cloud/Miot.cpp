#include "cloud/Miot.h"

#include <algorithm>
#include <chrono>
#include <thread>

#include "app/Log.h"

namespace xv {
namespace {

// Property table transcribed from the CW400/CW500 MIoT layouts. Service 6 is
// Xiaomi's grab-bag of vendor extensions, which is where the fill light and
// siren live.
const std::vector<MiotProperty> kDefaultProperties = {
    // --- Image ---
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On"}, {2, "Auto"}}},
    {"hdr-mode", "HDR", "Image", 2, 9, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 12, MiotType::Bool, true},
    {"time-watermark", "Timestamp overlay", "Image", 2, 4, MiotType::Bool, true},

    // --- Detection ---
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{1, "Low"}, {2, "High"}, {3, "Highest"}}},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30, 1, {},
     "Minutes to wait before raising the same alarm again."},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"human-detection", "Human detection", "Detection", 13, 4, MiotType::Bool, true},
    {"move-detection", "Frame change detection", "Detection", 13, 5, MiotType::Bool, true},

    // --- Tracking ---
    {"motion-tracking", "Track movement", "Tracking", 2, 8, MiotType::Bool, true},
    {"human-tracking", "Track people", "Tracking", 2, 10, MiotType::Bool, true},
    {"ai-frame", "Highlight detections", "Tracking", 2, 11, MiotType::Bool, true},

    // --- Lights and sound ---
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"hl-filllight-switch", "Fill light", "Lights and sound", 6, 16, MiotType::Bool, true},
    {"hl-filllight-lum", "Fill light brightness", "Lights and sound", 6, 11, MiotType::Int, true, 0, 100, 5},
    {"hl-audible-alarm", "Siren", "Lights and sound", 6, 10, MiotType::Bool, true},
    {"hl-nightvision-state", "Night vision active", "Lights and sound", 6, 17, MiotType::Bool, false},

    // --- Recording and storage ---
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Continuous"}, {1, "On motion"}, {2, "Off"}}},
    {"sd-status", "SD card", "Recording", 4, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"},
      {1, "Not inserted"},
      {2, "Low space"},
      {3, "Device error"},
      {4, "Formatting"},
      {5, "Ejected"},
      {6, "Not initialised"},
      {7, "Too small"},
      {8, "Incompatible"},
      {9, "File error"}}},
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},

    // --- Pan and tilt ---
    {"hl-get-location", "Current position", "Pan and tilt", 6, 12, MiotType::String, false},
    {"active-fav-area", "Active preset", "Pan and tilt", 9, 2, MiotType::Int, true, 0, 64, 1, {},
     "Writing a preset number moves the lens to that saved position."},
    {"fav-area", "Saved positions", "Pan and tilt", 9, 1, MiotType::String, false},

    // --- Dual-lens ---
    {"dome-switch", "Motorised lens on", "Dual lens", 6, 25, MiotType::Bool, true},
    {"box-switch", "Fixed lens on", "Dual lens", 6, 26, MiotType::Bool, true},
    {"box-dome-linkage", "Lens linkage", "Dual lens", 6, 27, MiotType::Enum, true, 0, 0, 1,
     {{-1, "Default"}, {0, "Off"}, {1, "On"}}},
};

const std::vector<MiotAction> kDefaultActions = {
    {"ptz-calibrate", "Calibrate pan and tilt", "Pan and tilt", 2, 1, false,
     "Re-homes the motor. The lens will sweep its full range."},
    {"ptz-calibrate-x", "Calibrate horizontal only", "Pan and tilt", 2, 3},
    {"ptz-calibrate-y", "Calibrate vertical only", "Pan and tilt", 2, 4},
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 4, 2, false},
};

const std::vector<MiotProperty> kC400Properties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "On"}, {1, "Off"}, {2, "Auto"}}},
    {"glimmer-full-color", "Low-light color", "Image", 2, 6, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Continuous"}, {1, "On motion"}, {2, "Off"}}},
    {"motion-tracking", "Track movement", "Tracking", 2, 8, MiotType::Bool, true},
    {"local-storage", "Local storage", "Recording", 2, 9, MiotType::Bool, true},
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"sd-total", "SD total (bytes)", "Recording", 4, 2, MiotType::Int, false, 0, 0, 1, {}, nullptr, MiotUnit::Bytes},
    {"sd-free", "SD free (bytes)", "Recording", 4, 3, MiotType::Int, false, 0, 0, 1, {}, nullptr, MiotUnit::Bytes},
    {"sd-used", "SD used (bytes)", "Recording", 4, 4, MiotType::Int, false, 0, 0, 1, {}, nullptr, MiotUnit::Bytes},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"baby-wake-switch", "Baby wake detection", "Detection", 7, 3, MiotType::Bool, true},
    {"babycry-switch", "Baby crying detection", "Detection", 7, 5, MiotType::Bool, true},
};

const std::vector<MiotAction> kC400Actions = {
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 4, 2, false},
};

// 2K Pro PTZ (chuangmi.camera.021a04), from its public specification
// (urn:miot-spec-v2:device:camera:0000A01C:chuangmi-021a04:3) and read back from
// a camera. Night vision counts 0 as on, as the C400 does. Storage is in KB:
// a 128 GB card reads 124,813,312. Pan and tilt is not in the specification at
// all; it is the MISS motor command, as on the CW400.
const std::vector<MiotProperty> kPtz2kProProperties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "On"}, {1, "Off"}, {2, "Auto"}}},
    {"wdr-mode", "Wide dynamic range", "Image", 2, 5, MiotType::Bool, true},
    {"glimmer-full-color", "Low-light color", "Image", 2, 6, MiotType::Bool, true},
    {"time-watermark", "Timestamp overlay", "Image", 2, 9, MiotType::Bool, true},
    {"motion-tracking", "Track movement", "Tracking", 2, 8, MiotType::Bool, true},
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Continuous"}, {1, "On motion"}, {2, "Off"}}},
    // No sd-status: both cameras read 4, "formatting", from a value last
    // updated weeks earlier while their cards were recording, so the property
    // is not kept current and would only mislead. The sizes below are.
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 0, 30, 1, {},
     "Minutes to wait before raising the same alarm again."},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"bluetooth-switch", "Bluetooth gateway", "Maintenance", 9, 1, MiotType::Bool, true},
};

const std::vector<MiotAction> kPtz2kProActions = {
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 4, 2, false},
};

// IMILAB EC3 (chuangmi.camera.025b02), from its public specification
// (urn:miot-spec-v2:device:camera:0000A01C:chuangmi-025b02:1) as upstream
// #19's diagnostics read it back. The 2K Pro PTZ's services without its
// tracking and Bluetooth gateway: night vision counts 0 as on and storage is in
// KB. Its card status had been updated two days before and matched the card,
// so unlike the 2K Pro's it is listed. The card actions are the 2K Pro's, at
// the same ids.
const std::vector<MiotProperty> kEc3Properties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "On"}, {1, "Off"}, {2, "Auto"}}},
    {"wdr-mode", "Wide dynamic range", "Image", 2, 5, MiotType::Bool, true},
    {"glimmer-full-color", "Low-light color", "Image", 2, 6, MiotType::Bool, true},
    {"time-watermark", "Timestamp overlay", "Image", 2, 9, MiotType::Bool, true},
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Continuous"}, {1, "On motion"}, {2, "Off"}}},
    {"sd-status", "SD card", "Recording", 4, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"},
      {1, "Not inserted"},
      {2, "Full"},
      {3, "Damaged"},
      {4, "Formatting"},
      {5, "Ejected"},
      {6, "Repairing"},
      {7, "Ejecting"}}},
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 0, 30, 1, {},
     "Minutes to wait before raising the same alarm again."},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
};

// IMILAB EC6 Dual Pro (chuangmi.camera.068ac1), from its public specification
// as #19's diagnostics read it. Night vision counts 0 as auto, sensitivity runs
// 0 to 2, the card sizes are in KB, and each lens has its own power switch in
// the vendor service.
const std::vector<MiotProperty> kEc6DualProperties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 4, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Auto"}, {1, "Off"}, {2, "On"}}},
    {"wdr-mode", "Wide dynamic range", "Image", 2, 6, MiotType::Bool, true},
    {"time-watermark", "Timestamp overlay", "Image", 2, 5, MiotType::Bool, true},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 14, MiotType::Bool, true},
    {"human-tracking", "Track people", "Tracking", 2, 9, MiotType::Bool, true},
    {"indicator-light", "Status LED", "Lights and sound", 4, 1, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 11, MiotType::Enum, true, 0, 0, 1,
     {{0, "Continuous"}, {1, "On motion"}, {2, "Off"}}},
    {"sd-status", "SD card", "Recording", 3, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"},
      {1, "Not inserted"},
      {2, "Full"},
      {3, "Damaged"},
      {4, "Formatting"},
      {5, "Ejected"},
      {6, "Repairing"},
      {7, "Ejecting"},
      {8, "Not initialised"},
      {9, "Low space"}}},
    {"sd-total", "SD total (KB)", "Recording", 3, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 3, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 3, 4, MiotType::Int, false},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30, 1, {},
     "Minutes to wait before raising the same alarm again."},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "Medium"}, {2, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"dome-switch", "Motorised lens on", "Dual lens", 20, 5, MiotType::Bool, true},
    {"box-switch", "Fixed lens on", "Dual lens", 20, 4, MiotType::Bool, true},
};

const std::vector<MiotAction> kEc6DualActions = {
    {"ptz-calibrate", "Calibrate pan and tilt", "Pan and tilt", 2, 3, false},
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 3, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 3, 2, false},
};

// The CW501D shares the CW500's stream protocol, but its MIoT spec has
// different enum values and several controls under different service ids.
const std::vector<MiotProperty> kCw501dProperties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Rotate image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"},
      {1, "On"},
      {2, "Auto"},
      {3, "Auto full color"},
      {4, "On full color"},
      {5, "Auto smart full color"}}},
    {"time-watermark", "Timestamp overlay", "Image", 2, 4, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On motion"}, {2, "Continuous"}}},
    {"motion-tracking", "Track movement", "Tracking", 2, 8, MiotType::Bool, true},
    {"hdr-mode", "HDR", "Image", 2, 9, MiotType::Bool, true},
    {"human-tracking", "Track people", "Tracking", 2, 10, MiotType::Bool, true},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 12,
     MiotType::Bool, true},
    {"hl-audible-alarm", "Sound and light warning", "Lights and sound", 2, 13,
     MiotType::Bool, true},
    {"box-dome-linkage", "Lens linkage", "Dual lens", 2, 14, MiotType::Enum, true, 0, 0, 1,
     {{-1, "Default"}, {0, "Off"}, {1, "On"}}},
    {"power-frequency", "Power frequency", "Image", 2, 17, MiotType::Enum, true, 0, 0, 1,
     {{0, "60 Hz"}, {1, "50 Hz"}, {2, "Auto"}}},

    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"sd-status", "SD card", "Recording", 4, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"},
      {1, "Not inserted"},
      {2, "Low space"},
      {3, "Device error"},
      {4, "Formatting"},
      {5, "Ejected"},
      {6, "Not initialised"},
      {7, "Too small"},
      {8, "Incompatible"},
      {9, "File error"}}},
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},

    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30, 1, {},
     "Minutes to wait before raising the same alarm again."},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "Medium"}, {2, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},

    {"fav-area", "Saved positions", "Pan and tilt", 9, 1, MiotType::String, true},
    {"active-fav-area", "Active preset", "Pan and tilt", 9, 2, MiotType::Int, true, 0, 64, 1, {},
     "Writing a preset number moves the lens to that saved position."},

    {"human-detection", "Human detection", "Detection", 13, 4, MiotType::Bool, true},
    {"move-detection", "Frame change detection", "Detection", 13, 5, MiotType::Bool, true},
    {"ai-detection-sensitivity", "AI sensitivity", "Detection", 13, 10, MiotType::Enum, true,
     0, 0, 1, {{0, "Low"}, {1, "Medium"}, {2, "High"}}},

    {"hl-filllight-switch", "White light", "Lights and sound", 21, 1, MiotType::Bool, true},
    {"hl-filllight-lum", "White light brightness", "Lights and sound", 21, 2,
     MiotType::Int, true, 1, 100, 1},
    {"dome-switch", "Motorised lens on", "Dual lens", 6, 25, MiotType::Bool, true},
};

const std::vector<MiotAction> kCw501dActions = {
    {"ptz-calibrate", "Calibrate pan and tilt", "Pan and tilt", 2, 1, false,
     "Re-homes the motor. The lens will sweep its full range."},
    {"ptz-calibrate-x", "Calibrate horizontal only", "Pan and tilt", 2, 3},
    {"ptz-calibrate-y", "Calibrate vertical only", "Pan and tilt", 2, 4},
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
};

const std::vector<MiotProperty> kC500ProProperties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 2, MiotType::Enum, true, 0, 180, 180,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "On"}, {1, "Off"}, {2, "Auto"}}},
    {"time-watermark", "Timestamp overlay", "Image", 2, 4, MiotType::Bool, true},
    {"glimmer-full-color", "Low-light color", "Image", 2, 6, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On motion"}, {2, "Continuous"}}},
    {"human-tracking", "Track people", "Tracking", 2, 11, MiotType::Bool, true},
    {"hdr-mode", "HDR", "Image", 2, 13, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On"}, {2, "Auto"}}},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 14, MiotType::Bool, true},
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"sd-status", "SD card", "Recording", 4, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"}, {1, "Not inserted"}, {2, "Full"}, {3, "Damaged"},
      {4, "Formatting"}, {5, "Ejected"}, {6, "Repairing"}, {7, "Ejecting"},
      {8, "Not initialised"}, {9, "Not enough space"}, {10, "File error"},
      {11, "Incompatible"}}},
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},
    {"remaining-recording-duration", "Remaining recording time (minutes)", "Recording", 4, 6,
     MiotType::Int, false},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {2, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"babycry-detection", "Baby crying detection", "Detection", 8, 10, MiotType::Bool, true},
    {"sound-detection", "Sound detection", "Detection", 8, 11, MiotType::Bool, true},
    {"pet-detection", "Pet detection", "Detection", 8, 12, MiotType::Bool, true},
    {"fav-area", "Saved positions", "Pan and tilt", 10, 1, MiotType::String, true},
    {"active-fav-area", "Active preset", "Pan and tilt", 10, 2, MiotType::Int, true, 0, 64, 1,
     {}, "Writing a preset number moves the lens to that saved position."},
    {"cruise-switch", "Cruise", "Pan and tilt", 11, 1, MiotType::Bool, true},
    {"cruise-cycle", "Cruise cycle (minutes)", "Pan and tilt", 11, 2, MiotType::Int, true, 0, 1440},
    {"cruise-start-time", "Cruise starts", "Pan and tilt", 11, 3, MiotType::String, true},
    {"cruise-end-time", "Cruise ends", "Pan and tilt", 11, 4, MiotType::String, true},
    {"cruise-repetition", "Cruise repetition", "Pan and tilt", 11, 5, MiotType::String, true},
    {"cruise-mode", "Cruise mode", "Pan and tilt", 11, 6, MiotType::Enum, true, 0, 0, 1,
     {{0, "Panoramic"}, {1, "Fixed point"}}},
    {"cruise-position", "Cruise positions", "Pan and tilt", 11, 7, MiotType::String, true},
    {"smart-care", "Smart care", "Detection", 13, 1, MiotType::Bool, true},
    {"smart-care-area", "Smart care area", "Detection", 13, 2, MiotType::String, true},
    {"smart-care-mode", "Smart care mode", "Detection", 13, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Key areas"}, {2, "No movement"}}},
    {"smart-care-time-period", "Smart care active period", "Detection", 13, 4,
     MiotType::String, true},
};

const std::vector<MiotAction> kC500ProActions = {
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 4, 2, false},
};

// These catalogued C500 revisions share the same service and property ids.
const std::vector<MiotProperty> kMxiangC500Properties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On"}, {2, "Auto"}}},
    {"image-rollover", "Flip image", "Image", 2, 4, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {90, "90 degrees"}, {180, "Upside down"}, {270, "270 degrees"}}},
    {"time-watermark", "Timestamp overlay", "Image", 2, 5, MiotType::Bool, true},
    {"glimmer-full-color", "Low-light color", "Image", 2, 7, MiotType::Bool, true},
    {"motion-tracking", "Track movement", "Tracking", 2, 8, MiotType::Bool, true},
    {"human-tracking", "Track people", "Tracking", 2, 9, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 11, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On motion"}, {2, "Continuous"}}},
    {"local-storage", "Local storage", "Recording", 2, 12, MiotType::Bool, true},
    {"hdr-mode", "HDR", "Image", 2, 13, MiotType::Bool, true},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 14, MiotType::Bool, true},
    {"auto-sound-light-warning", "Automatic sound and light warning", "Lights and sound", 2, 15, MiotType::Bool, true},
    {"hl-audible-alarm", "Siren and warning light", "Lights and sound", 2, 16, MiotType::Bool, true},
    {"sd-total", "SD total (KB)", "Recording", 3, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 3, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 3, 4, MiotType::Int, false},
    {"indicator-light", "Status LED", "Lights and sound", 4, 1, MiotType::Bool, true},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "Medium"}, {2, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"pet-detection", "Pet detection", "Detection", 8, 3, MiotType::Bool, true},
    {"human-detection", "Human detection", "Detection", 8, 6, MiotType::Bool, true},
    {"move-detection", "Frame change detection", "Detection", 8, 7, MiotType::Bool, true},
    {"babycry-detection", "Baby crying detection", "Detection", 8, 8, MiotType::Bool, true},
    {"pet-tracking", "Track pets", "Tracking", 8, 21, MiotType::Bool, true},
};

const std::vector<MiotProperty> kMxiangC500CnEnProperties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {90, "90 degrees"}, {180, "Upside down"}, {270, "270 degrees"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On"}, {2, "Auto"}}},
    {"time-watermark", "Timestamp overlay", "Image", 2, 4, MiotType::Bool, true},
    {"glimmer-full-color", "Low-light color", "Image", 2, 6, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On motion"}, {2, "Continuous"}}},
    {"motion-tracking", "Track movement", "Tracking", 2, 8, MiotType::Bool, true},
    {"local-storage", "Local storage", "Recording", 2, 9, MiotType::Bool, true},
    {"human-tracking", "Track people", "Tracking", 2, 11, MiotType::Bool, true},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 14, MiotType::Bool, true},
    {"auto-sound-light-warning", "Automatic sound and light warning", "Lights and sound", 2, 15, MiotType::Bool, true},
    {"hl-audible-alarm", "Siren and warning light", "Lights and sound", 2, 16, MiotType::Bool, true},
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "Medium"}, {2, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"pet-detection", "Pet detection", "Detection", 8, 5, MiotType::Bool, true},
    {"human-detection", "Human detection", "Detection", 8, 8, MiotType::Bool, true},
    {"move-detection", "Frame change detection", "Detection", 8, 9, MiotType::Bool, true},
    {"babycry-detection", "Baby crying detection", "Detection", 8, 10, MiotType::Bool, true},
    {"pet-tracking", "Track pets", "Tracking", 8, 22, MiotType::Bool, true},
    {"human-close-up", "Human close-up", "Tracking", 8, 23, MiotType::Bool, true},
    {"warning-light-switch", "Warning light", "Lights and sound", 18, 3, MiotType::Bool, true},
    {"warning-audio-switch", "Warning siren", "Lights and sound", 18, 4, MiotType::Bool, true},
};

const std::vector<MiotProperty> kXiaomiC500aProperties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On"}, {2, "Auto"}}},
    {"image-rollover", "Flip image", "Image", 2, 4, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {90, "90 degrees"}, {180, "Upside down"}, {270, "270 degrees"}}},
    {"time-watermark", "Timestamp overlay", "Image", 2, 5, MiotType::Bool, true},
    {"glimmer-full-color", "Low-light color", "Image", 2, 7, MiotType::Bool, true},
    {"human-tracking", "Track people", "Tracking", 2, 9, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 11, MiotType::Enum, true, 0, 0, 1,
     {{0, "Continuous"}, {1, "On motion"}, {2, "Off"}}},
    {"sd-total", "SD total (KB)", "Recording", 3, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 3, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 3, 4, MiotType::Int, false},
    {"indicator-light", "Status LED", "Lights and sound", 4, 1, MiotType::Bool, true},
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "Medium"}, {2, "High"}}},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String, true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String, true},
    {"pet-detection", "Pet detection", "Detection", 8, 3, MiotType::Bool, true},
    {"human-detection", "Human detection", "Detection", 8, 6, MiotType::Bool, true},
    {"move-detection", "Frame change detection", "Detection", 8, 7, MiotType::Bool, true},
    {"pet-tracking", "Track pets", "Tracking", 8, 22, MiotType::Bool, true},
    {"human-close-up", "Human close-up", "Tracking", 8, 23, MiotType::Bool, true},
    {"ai-detection-sensitivity", "AI sensitivity", "Detection", 8, 28, MiotType::Enum, true, 0, 0, 1,
     {{0, "Low"}, {1, "Medium"}, {2, "High"}}},
};

const std::vector<MiotAction> kMxiangC500Actions = {
    {"ptz-calibrate", "Calibrate pan and tilt", "Pan and tilt", 2, 1, false,
     "Re-homes the motor. The lens will sweep its full range."},
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 3, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 3, 2, false},
};

const std::vector<MiotAction> kMxiangC500CnEnActions = {
    {"ptz-calibrate", "Calibrate pan and tilt", "Pan and tilt", 2, 1, false,
     "Re-homes the motor. The lens will sweep its full range."},
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 4, 2, false},
};

const std::vector<MiotProperty> kNoProperties;
const std::vector<MiotAction> kNoActions;

bool usesDefaultProperties(const std::string& model) {
    return isDualLens(model) || model.find("hlc8") != std::string::npos;
}

std::vector<MiotProperty> cw300Properties(int humanDetectionPiid, int moveDetectionPiid) {
    // The Chinese moc001 and global/EU moc006 specifications agree on this
    // layout except for the two AI-detection property ids passed in here.
    return {
        // --- Image ---
        {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
        {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
         {{0, "Off"}, {1, "On"}, {2, "Auto"}}},
        {"image-rollover", "Rotate image", "Image", 2, 4, MiotType::Enum, true, 0, 0, 1,
         {{0, "Normal"}, {90, "90 degrees"}, {180, "Upside down"}, {270, "270 degrees"}}},
        {"time-watermark", "Timestamp overlay", "Image", 2, 5, MiotType::Bool, true},
        {"image-distortion-correction", "Distortion correction", "Image", 2, 14,
         MiotType::Bool, true},

        // --- Detection ---
        {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
        {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true,
         0, 0, 1, {{0, "Low"}, {1, "Medium"}, {2, "High"}}},
        {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30,
         1, {}, "Minutes to wait before raising the same alarm again."},
        {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String,
         true},
        {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String,
         true},
        {"human-detection", "Human detection", "Detection", 8, humanDetectionPiid,
         MiotType::Bool, true},
        {"move-detection", "Frame change detection", "Detection", 8, moveDetectionPiid,
         MiotType::Bool, true},

        // --- Tracking ---
        {"human-tracking", "Track people", "Tracking", 2, 9, MiotType::Bool, true},
        {"ai-frame", "Highlight detections", "Tracking", 2, 10, MiotType::Bool, true},

        // --- Lights and sound ---
        {"indicator-light", "Status LED", "Lights and sound", 4, 1, MiotType::Bool, true},
        {"hl-filllight-switch", "Fill light", "Lights and sound", 16, 1, MiotType::Bool,
         true},
        {"auto-sound-light-warning", "Automatic sound and light warning",
         "Lights and sound", 2, 15, MiotType::Bool, true},
        // Keep the established key so the live-view Alarm button uses this
        // model's manual warning switch.
        {"hl-audible-alarm", "Siren and warning light", "Lights and sound", 2, 16,
         MiotType::Bool, true},

        // --- Recording and storage ---
        {"recording-mode", "Recording mode", "Recording", 2, 11, MiotType::Enum, true, 0,
         0, 1, {{0, "Off"}, {1, "On motion"}, {2, "Continuous"}}},
        {"sd-status", "SD card status", "Recording", 3, 1, MiotType::Int, false},
        {"sd-total", "SD total (KB)", "Recording", 3, 2, MiotType::Int, false},
        {"sd-free", "SD free (KB)", "Recording", 3, 3, MiotType::Int, false},
        {"sd-used", "SD used (KB)", "Recording", 3, 4, MiotType::Int, false},
    };
}

const std::vector<MiotProperty> kCw300Moc001Properties = cw300Properties(14, 15);
const std::vector<MiotProperty> kCw300Moc006Properties = cw300Properties(22, 23);

// Property ids and enum values from the public isa.camera.700sa specification.
// Although the CW700S has wide and telephoto sensors, Xiaomi presents them as
// one hybrid-zoom camera and does not publish independent lens switches.
const std::vector<MiotProperty> kCw700sProperties = {
    // --- Image ---
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"},
      {1, "On"},
      {2, "Auto"},
      {3, "Auto full colour"},
      {4, "Full colour"},
      {5, "Smart full colour"}}},
    {"image-rollover", "Rotate image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {90, "90 degrees"}, {180, "Upside down"}, {270, "270 degrees"}}},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 12,
     MiotType::Bool, true},
    {"time-watermark", "Timestamp overlay", "Image", 2, 4, MiotType::Bool, true},

    // --- Detection ---
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true},
    {"detection-sensitivity", "Sensitivity", "Detection", 5, 3, MiotType::Enum, true,
     0, 0, 1, {{1, "Low"}, {2, "Medium"}, {3, "High"}}},
    {"alarm-interval", "Alarm interval", "Detection", 5, 2, MiotType::Int, true, 1, 30,
     1, {}, "Minutes to wait before raising the same alarm again."},
    {"motion-detection-start-time", "Active from", "Detection", 5, 4, MiotType::String,
     true},
    {"motion-detection-end-time", "Active until", "Detection", 5, 5, MiotType::String,
     true},
    {"human-detection", "Human detection", "Detection", 13, 4, MiotType::Bool, true},
    {"move-detection", "Frame change detection", "Detection", 13, 5, MiotType::Bool,
     true},

    // --- Tracking ---
    {"motion-tracking", "Track movement", "Tracking", 2, 8, MiotType::Bool, true},
    {"human-tracking", "Track people", "Tracking", 2, 10, MiotType::Bool, true},
    {"ai-frame", "Highlight detections", "Tracking", 2, 11, MiotType::Bool, true},

    // --- Lights and sound ---
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"hl-filllight-switch", "Fill light", "Lights and sound", 6, 16, MiotType::Bool,
     true},
    {"hl-filllight-lum", "Fill light brightness", "Lights and sound", 6, 11,
     MiotType::Int, true, 0, 100, 5},
    {"hl-audible-alarm", "Siren", "Lights and sound", 6, 10, MiotType::Bool, true},
    {"hl-nightvision-state", "Night vision active", "Lights and sound", 6, 17,
     MiotType::Bool, false},

    // --- Recording and storage ---
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0,
     0, 1, {{0, "Off"}, {1, "On motion"}, {2, "Continuous"}}},
    {"sd-status", "SD card", "Recording", 4, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"},
      {1, "Not inserted"},
      {2, "Low space"},
      {3, "Device error"},
      {4, "Formatting"},
      {5, "Ejected"},
      {6, "Not initialised"},
      {7, "Too small"},
      {8, "Incompatible"},
      {9, "File error"}}},
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},

    // --- Pan and tilt ---
    {"hl-get-location", "Current position", "Pan and tilt", 6, 12, MiotType::String,
     false},
    {"active-fav-area", "Active preset", "Pan and tilt", 9, 2, MiotType::Int, true, 0,
     64, 1, {}, "Writing a preset number moves the lens to that saved position."},
    {"fav-area", "Saved positions", "Pan and tilt", 9, 1, MiotType::String, false},
};

const std::vector<MiotAction> kCw300Actions = {
    {"ptz-calibrate", "Calibrate pan and tilt", "Pan and tilt", 2, 1, false,
     "Re-homes the motor. The lens will sweep its full range."},
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 3, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 3, 2, false},
};

const std::vector<MiotAction> kCw700sActions = {
    {"ptz-calibrate", "Calibrate pan and tilt", "Pan and tilt", 2, 1, false,
     "Re-homes the motor. The lens will sweep its full range."},
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 4, 2, false},
};

// C701 Pro global MIoT specification (xiaomi.camera.083ae2).
// Deliberately separate from C701 and CW500. Only documented properties;
// no storage actions or unsupported playback/second stream are enabled.
const std::vector<MiotProperty> kC701ProProperties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "On"}, {1, "Off"}, {2, "Auto"}}},
    {"time-watermark", "Timestamp overlay", "Image", 2, 4, MiotType::Bool, true},
    {"glimmer-full-color", "Low-light color", "Image", 2, 6, MiotType::Bool, true},
    {"image-distortion-correction", "Distortion correction", "Image", 2, 14, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 23, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"zoom-ratio", "Camera zoom", "Image", 2, 21, MiotType::Enum, true, 0, 0, 1,
     {{10, "1x"}, {20, "2x"}, {30, "3x"}, {40, "4x"}, {50, "5x"},
      {60, "6x"}, {70, "7x"}, {80, "8x"}, {90, "9x"}}},
    {"human-tracking", "Track people", "Tracking", 2, 11, MiotType::Bool, true},
    {"ptz-camera", "PTZ status", "Pan and tilt", 2, 10, MiotType::Bool, false},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Off"}, {1, "On motion"}, {2, "Continuous"}}},
    {"sd-status", "SD card status", "Recording", 4, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"}, {1, "Not inserted"}, {2, "Full"}, {3, "Damaged"},
      {4, "Formatting"}, {5, "Ejected"}, {6, "Repairing"}, {7, "Ejecting"},
      {8, "Uninitialized"}, {9, "Low space"}, {10, "Invalid files"}, {11, "Incompatible"}}},
};

// The Loock V5 Max smart lock (loock.lock.fcl201), whose peephole camera runs
// on the lock's own battery. Read from the cloud's copy of its properties, so
// opening settings does not wake the peephole; a change does reach the lock,
// and fails while the peephole sleeps. Ids and meanings are from its MIoT spec
// and Mi Home's plugin (1010898): 7.1 is not a camera switch here but whether
// someone appearing is recorded, and the plugin's work modes are combinations
// of 7.1, 11.5 and 7.6. Local build only.
const std::vector<MiotProperty> kLoockFcl201Properties = {
    // --- Status ---
    {"door-state", "Door", "Status", 3, 1021, MiotType::Enum, false, 0, 0, 1,
     {{16, "Locked"}, {20, "Locked"}, {24, "Locked"}, {28, "Locked"},
      {32, "Unlocked"}, {36, "Unlocked"}, {40, "Unlocked"}, {44, "Unlocked"},
      {48, "Left open too long"}, {52, "Left open too long"}, {56, "Left open too long"},
      {60, "Left open too long"}, {64, "Ajar"}, {68, "Ajar"}, {72, "Ajar"}, {76, "Ajar"}}},
    {"main-battery", "Main battery", "Status", 10, 1, MiotType::Int, false, 0, 100, 1, {},
     "The removable battery that powers the peephole and face recognition.", MiotUnit::Percent},
    {"backup-battery", "Backup battery", "Status", 4, 1003, MiotType::Int, false, 0, 100, 1, {},
     "The small battery that keeps the lock itself working.", MiotUnit::Percent},
    {"peephole-firmware", "Peephole firmware", "Status", 11, 13, MiotType::String, false},
    {"wifi-firmware", "Wi-Fi module firmware", "Status", 11, 10, MiotType::String, false},

    // --- Image ---
    {"night-shot", "Night vision", "Image", 7, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Auto"}, {1, "On"}, {2, "Off"}}},
    {"glimmer-full-color", "Low-light color", "Image", 11, 6, MiotType::Bool, true, 0, 0, 1, {},
     "Keeps the picture in color when there is very little light."},
    {"wdr-mode", "Wide dynamic range", "Image", 7, 5, MiotType::Bool, true, 0, 0, 1, {},
     "Has no effect in black-and-white night vision."},
    {"image-distortion-correction", "Distortion correction", "Image", 7, 8, MiotType::Bool, true},

    // --- Recording ---
    {"appear-recording", "Record when someone appears", "Recording", 7, 1, MiotType::Bool, true, 0,
     0, 1, {},
     "Off records only when the doorbell is pressed or the lock raises an alert. Mi Home's power "
     "saving mode turns it off."},
    {"appear-delay", "Start recording after", "Recording", 11, 5, MiotType::Enum, true, 0, 0, 1,
     {{0, "At once"}, {5, "5 seconds"}, {10, "10 seconds"}, {15, "15 seconds"},
      {30, "30 seconds"}, {60, "60 seconds"}},
     "How long someone has to be at the door. At once is Mi Home's real-time monitoring mode, "
     "10 seconds its stay capture mode."},
    {"detection-distance", "Detection distance", "Recording", 8, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "About 3 m"}, {1, "About 1.5 m"}, {2, "About 0.8 m"}}},
    {"recording-start", "Recording from", "Recording", 8, 4, MiotType::Time, true, 0, 0, 1, {},
     "The same start and end means all day."},
    {"recording-end", "Recording until", "Recording", 8, 5, MiotType::Time, true, 0, 0, 1, {},
     "The same start and end means all day."},

    // --- Live view ---
    {"eco", "Live view only on events", "Live view", 7, 6, MiotType::Bool, true, 0, 0, 1, {},
     "The peephole sleeps until the doorbell is pressed or the lock raises an alert, which saves "
     "the battery. Off lets you watch at any time within the hours below, and the battery runs "
     "down several times faster. Mi Home's power saving mode turns it on."},
    {"live-view-start", "Live view from", "Live view", 11, 8, MiotType::Time, true, 0, 0, 1, {},
     "The same start and end means all day."},
    {"live-view-end", "Live view until", "Live view", 11, 9, MiotType::Time, true, 0, 0, 1, {},
     "The same start and end means all day."},

    // --- Indoor screen ---
    {"auto-screen-on", "Turn on when the doorbell rings", "Indoor screen", 11, 1, MiotType::Bool,
     true},
    {"screen-on-duration", "Screen-on time", "Indoor screen", 11, 2, MiotType::Enum, true, 0, 0, 1,
     {{10, "10 seconds"}, {15, "15 seconds"}, {20, "20 seconds"}}},

    // --- Loitering warning ---
    {"loiter-warning", "Warn people who loiter", "Loitering warning", 11, 17, MiotType::Bool, true,
     0, 0, 1, {},
     "The lock speaks a warning when someone stays at the door. Only works while the peephole is "
     "online."},
    {"loiter-warning-time", "Warn after", "Loitering warning", 11, 18, MiotType::Enum, true, 0, 0, 1,
     {{10, "10 seconds"}, {30, "30 seconds"}, {60, "60 seconds"}, {120, "120 seconds"},
      {300, "300 seconds"}}},
    {"loiter-warning-voice", "Warning voice", "Loitering warning", 11, 19, MiotType::Enum, true, 0,
     0, 1, {{1, "Voice 1"}, {2, "Voice 2"}}},
};

// mijia.camera.v1 on pre-MISS firmware has no MIoT properties at all. Mi Home's
// plugin (1000205) drives it with miio get_prop and set_* calls instead, which
// go through the cloud's /home/rpc/<did>. The table gives each miio property a
// made-up siid/piid so the settings view can treat it like any other; the
// mapping below turns them into miio names and values. Local build only.
const std::vector<MiotProperty> kMijiaV1Properties = {
    {"on", "Camera on", "Image", 2, 1, MiotType::Bool, true},
    {"image-rollover", "Flip image", "Image", 2, 2, MiotType::Enum, true, 0, 0, 1,
     {{0, "Normal"}, {180, "Upside down"}}},
    {"night-shot", "Night vision", "Image", 2, 3, MiotType::Enum, true, 0, 0, 1,
     {{0, "Auto"}, {1, "Off"}, {2, "On"}}},
    {"time-watermark", "Timestamp overlay", "Image", 2, 4, MiotType::Bool, true},
    {"wdr-mode", "Wide dynamic range", "Image", 2, 5, MiotType::Bool, true},
    {"indicator-light", "Status LED", "Lights and sound", 3, 1, MiotType::Bool, true},
    {"recording-mode", "Recording mode", "Recording", 2, 7, MiotType::Enum, true, 0, 0, 1,
     {{0, "Continuous"}, {1, "On motion"}, {2, "Off"}}},
    {"sd-status", "SD card status", "Recording", 4, 1, MiotType::Enum, false, 0, 0, 1,
     {{0, "Ready"}, {1, "Not inserted"}, {2, "Full"}, {3, "Damaged"},
      {4, "Formatting"}, {5, "Ejected"}}},
    // From sd_storge, which answers in bytes; kept in KB here because a card's
    // size in bytes does not fit MiotValue's int.
    {"sd-total", "SD total (KB)", "Recording", 4, 2, MiotType::Int, false},
    {"sd-free", "SD free (KB)", "Recording", 4, 3, MiotType::Int, false},
    {"sd-used", "SD used (KB)", "Recording", 4, 4, MiotType::Int, false},
    // From getAlarmConfig rather than get_prop; see kAlarmSiid.
    {"motion-detection", "Motion detection", "Detection", 5, 1, MiotType::Bool, true, 0, 0, 1, {},
     "Turning it on uses Mi Home's default hours, 08:00 to 20:00. Change the hours in Mi Home."},
    {"motion-alerts", "Motion alerts", "Detection", 5, 2, MiotType::Bool, true, 0, 0, 1, {},
     "Whether Mi Home sends a notification when motion is detected."},
    {"band-nearby", "Sleep when your band is near", "Detection", 6, 1, MiotType::Bool, true, 0, 0, 1,
     {}, "Turns the camera off while the band chosen in Mi Home is nearby. Choose the band in Mi Home."},
};

const std::vector<MiotAction> kMijiaV1Actions = {
    {"restart-device", "Restart camera", "Maintenance", 2, 2, true,
     "The camera will be offline for around a minute."},
    {"sd-format", "Format SD card", "Maintenance", 4, 1, true,
     "Erases every recording on the card. This cannot be undone."},
    {"sd-eject", "Eject SD card", "Maintenance", 4, 2, false},
};

// The miio call behind each action, by action key.
const char* miioAction(std::string_view key) {
    if (key == "restart-device") {
        return "restart_device";
    }
    if (key == "sd-format") {
        return "sd_format";
    }
    if (key == "sd-eject") {
        return "sd_umount";
    }
    return nullptr;
}

enum class MiioKind {
    OnOff,  // "on" / "off" <-> true / false
    Flip,   // "on" / "off" <-> 180 / 0
    Number, // "0" <-> 0, written as a number
    Record, // "off" continuous, "on" on motion, "stop" off <-> 0 / 1 / 2
};

struct MiioProperty {
    int siid;
    int piid;
    const char* name;
    const char* setter;
    MiioKind kind;
};

const MiioProperty kMijiaV1Miio[] = {
    {2, 1, "power", "set_power", MiioKind::OnOff},
    {2, 2, "flip", "set_flip", MiioKind::Flip},
    {2, 3, "night_mode", "set_night_mode", MiioKind::Number},
    {2, 4, "watermark", "set_watermark", MiioKind::OnOff},
    {2, 5, "wdr", "set_wdr", MiioKind::OnOff},
    {3, 1, "light", "set_light", MiioKind::OnOff},
    {2, 7, "motion_record", "set_motion_record", MiioKind::Record},
    {4, 1, "sdcard_status", nullptr, MiioKind::Number},
    {6, 1, "band_nearby", "set_band_nearby", MiioKind::OnOff},
};

// getAlarmConfig answers [mode, 1, start hour, start minute, end hour, end
// minute, alerts, interval] on the v1; mode 0 is off. setAlarmConfig takes the
// same array back. These two properties are read from and written into it.
constexpr int kAlarmSiid = 5;
constexpr int kAlarmModePiid = 1;
constexpr int kAlarmAlertsPiid = 2;
constexpr size_t kAlarmFields = 8;

const MiioProperty* miioProperty(int siid, int piid) {
    for (const auto& property : kMijiaV1Miio) {
        if (property.siid == siid && property.piid == piid) {
            return &property;
        }
    }
    return nullptr;
}

// The value the settings view works with, or null when the camera has none.
Json miioToValue(MiioKind kind, const Json& raw) {
    if (!raw.is_string()) {
        return raw.is_number_integer() && kind == MiioKind::Number ? raw : Json();
    }
    const std::string text = raw.get<std::string>();
    switch (kind) {
    case MiioKind::OnOff: return text == "on";
    case MiioKind::Flip: return text == "on" ? 180 : 0;
    case MiioKind::Number:
        try {
            return std::stoi(text);
        } catch (const std::exception&) {
            return Json();
        }
    case MiioKind::Record: return text == "off" ? 0 : text == "stop" ? 2 : 1;
    }
    return Json();
}

Json miioFromValue(MiioKind kind, const Json& value) {
    switch (kind) {
    case MiioKind::OnOff: return value.is_boolean() && value.get<bool>() ? "on" : "off";
    case MiioKind::Flip: return value.is_number() && value.get<int>() != 0 ? "on" : "off";
    case MiioKind::Number: return value;
    case MiioKind::Record: {
        const int mode = value.is_number() ? value.get<int>() : 1;
        return mode == 0 ? "off" : mode == 2 ? "stop" : "on";
    }
    }
    return value;
}

// One miio call through the cloud. Returns the call's result, or null with
// error set.
Json miioCall(const AccountConfig& account, const std::string& did, const char* method,
              const Json& params, std::string& error) {
    const Json response = Bridge::instance().call(
        "cloud.raw", Json{
                         {"user_id", account.userId},
                         {"region", account.region},
                         {"path", "/home/rpc/" + did},
                         {"params", Json{{"method", method}, {"params", params}}.dump()},
                     });
    if (!responseOk(response)) {
        error = responseError(response);
        return Json();
    }
    return response.value("result", Json());
}

} // namespace

const std::vector<MiotProperty>& cameraProperties(const std::string& model) {
    if (isMijiaV1(model)) {
        return kMijiaV1Properties;
    }
    if (model == "xiaomi.camera.083ae2") {
        return kC701ProProperties;
    }
    if (model == "isa.camera.cw501d") {
        return kCw501dProperties;
    }
    if (isC400(model)) {
        return kC400Properties;
    }
    if (isPtz2kPro(model)) {
        return kPtz2kProProperties;
    }
    if (isEc3(model)) {
        return kEc3Properties;
    }
    if (isEc6Dual(model)) {
        return kEc6DualProperties;
    }
    if (isC500(model)) {
        if (model == "chuangmi.camera.061a03") {
            return kC500ProProperties;
        }
        if (model == "mxiang.camera.c500cn" || model == "mxiang.camera.c500en") {
            return kMxiangC500CnEnProperties;
        }
        if (model == "xiaomi.camera.c500a") {
            return kXiaomiC500aProperties;
        }
        return kMxiangC500Properties;
    }
    if (model == "mxiang.camera.moc001") {
        return kCw300Moc001Properties;
    }
    if (model == "mxiang.camera.moc006") {
        return kCw300Moc006Properties;
    }
    if (isCw700s(model)) {
        return kCw700sProperties;
    }
    if (model == "loock.lock.fcl201") {
        return kLoockFcl201Properties;
    }
    return usesDefaultProperties(model) ? kDefaultProperties : kNoProperties;
}

const std::vector<MiotAction>& cameraActions(const std::string& model) {
    if (isMijiaV1(model)) {
        return kMijiaV1Actions;
    }
    if (model == "isa.camera.cw501d") {
        return kCw501dActions;
    }
    if (isC400(model)) {
        return kC400Actions;
    }
    if (isPtz2kPro(model) || isEc3(model)) {
        return kPtz2kProActions;
    }
    if (isEc6Dual(model)) {
        return kEc6DualActions;
    }
    if (isC500(model)) {
        if (model == "chuangmi.camera.061a03") {
            return kC500ProActions;
        }
        if (model == "mxiang.camera.c500cn" || model == "mxiang.camera.c500en") {
            return kMxiangC500CnEnActions;
        }
        return kMxiangC500Actions;
    }
    if (isCw300(model)) {
        return kCw300Actions;
    }
    if (isCw700s(model)) {
        return kCw700sActions;
    }
    return usesDefaultProperties(model) ? kDefaultActions : kNoActions;
}

bool miotSetResultOk(const Json& response, int siid, int piid, std::string& error) {
    if (!response.contains("result") || !response["result"].is_array()) {
        error = "the camera returned an unexpected property write result";
        return false;
    }

    const Json& results = response["result"];
    const Json* propertyResult = nullptr;
    for (const auto& result : results) {
        if (result.is_object() && result.value("siid", -1) == siid &&
            result.value("piid", -1) == piid) {
            propertyResult = &result;
            break;
        }
    }
    if (propertyResult == nullptr && results.size() == 1 && results[0].is_object() &&
        !results[0].contains("siid") && !results[0].contains("piid")) {
        propertyResult = &results[0];
    }
    if (propertyResult == nullptr || !propertyResult->contains("code") ||
        !(*propertyResult)["code"].is_number_integer()) {
        error = "the camera returned no result for the requested property";
        return false;
    }

    const int code = (*propertyResult)["code"].get<int>();
    if (code != 0) {
        error = "the camera rejected the setting (code " + std::to_string(code) + ")";
        return false;
    }

    error.clear();
    return true;
}

const MiotProperty* findCameraProperty(const std::string& model, std::string_view key) {
    for (const auto& property : cameraProperties(model)) {
        if (key == property.key) {
            return &property;
        }
    }
    return nullptr;
}

MiotClient::MiotClient(AccountConfig account, std::string did, std::string model)
    : account_(std::move(account)), did_(std::move(did)), model_(std::move(model)) {}

bool MiotClient::refresh(std::string& error) {
    if (isMijiaV1(model_)) {
        return refreshMiio(error);
    }

    Json props = Json::array();
    for (const auto& property : cameraProperties(model_)) {
        props.push_back(Json{{"siid", property.siid}, {"piid", property.piid}});
    }

    const Json response = Bridge::instance().call("miot.get", Json{
                                                                  {"user_id", account_.userId},
                                                                  {"region", account_.region},
                                                                  {"did", did_},
                                                                  {"props", props},
                                                              });

    if (!responseOk(response)) {
        error = responseError(response);
        return false;
    }

    const Json& result = response["result"];
    if (!result.is_array()) {
        error = "the camera returned an unexpected property list";
        return false;
    }

    std::vector<MiotValue> values;
    values.reserve(result.size());

    for (const auto& entry : result) {
        if (!entry.is_object()) {
            continue;
        }
        MiotValue value;
        value.siid = entry.value("siid", 0);
        value.piid = entry.value("piid", 0);
        value.code = entry.value("code", -1);
        // A non-zero code means this model does not implement the property, so
        // it is recorded but stays hidden in the UI.
        value.present = value.code == 0 && entry.contains("value");
        if (value.present) {
            value.value = entry["value"];
        }
        values.push_back(std::move(value));
    }

    {
        const std::scoped_lock lock(mutex_);
        values_ = std::move(values);
    }
    return true;
}

std::optional<MiotValue> MiotClient::find(int siid, int piid) const {
    const std::scoped_lock lock(mutex_);
    for (const auto& value : values_) {
        if (value.siid == siid && value.piid == piid) {
            return value;
        }
    }
    return std::nullopt;
}

bool MiotClient::supported(const MiotProperty& property) const {
    const std::optional<MiotValue> value = find(property.siid, property.piid);
    return value.has_value() && value->present;
}

bool MiotClient::write(const MiotProperty& property, const Json& value, std::string& error) {
    if (isMijiaV1(model_)) {
        if (!writeMiio(property, value, error)) {
            XV_WARN("could not set {}: {}", property.key, error);
            return false;
        }
        return verify(property, value, error);
    }

    const Json response = Bridge::instance().call(
        "miot.set", Json{
                        {"user_id", account_.userId},
                        {"region", account_.region},
                        {"did", did_},
                        {"props", Json::array({Json{{"siid", property.siid},
                                                    {"piid", property.piid},
                                                    {"value", value}}})},
                    });

    if (!responseOk(response)) {
        error = responseError(response);
        XV_WARN("could not set {}: {}", property.key, error);
        return false;
    }
    if (!miotSetResultOk(response, property.siid, property.piid, error)) {
        XV_WARN("could not set {}: {}", property.key, error);
        return false;
    }

    return verify(property, value, error);
}

bool MiotClient::verify(const MiotProperty& property, const Json& value, std::string& error) {
    if (property.type == MiotType::Bool || property.type == MiotType::Enum ||
        property.type == MiotType::Time) {
        constexpr int kVerificationAttempts = 5;
        constexpr auto kVerificationInterval = std::chrono::seconds(1);
        Json lastValue;
        bool valuePresent = false;
        std::string readError;

        for (int attempt = 0; attempt < kVerificationAttempts; ++attempt) {
            if (attempt > 0) {
                std::this_thread::sleep_for(kVerificationInterval);
            }
            readError.clear();
            if (!refresh(readError)) {
                continue;
            }

            const std::optional<MiotValue> current = find(property.siid, property.piid);
            if (!current.has_value() || !current->present) {
                continue;
            }
            lastValue = current->value;
            valuePresent = true;
            // A camera that reports a boolean as 0 or 1 has still taken a
            // written true or false.
            const bool matches = property.type == MiotType::Bool
                                     ? miotTruthy(lastValue) == miotTruthy(value)
                                     : lastValue == value;
            if (matches) {
                XV_INFO("set {} on {}", property.key, did_);
                error.clear();
                return true;
            }
        }

        if (!readError.empty()) {
            error = "the setting was accepted but could not be verified: " + readError;
        } else if (valuePresent) {
            error = "the camera kept value " + lastValue.dump() + " instead of " + value.dump();
        } else {
            error = "the setting was accepted but was absent from the camera's refreshed values";
        }
        XV_WARN("could not verify {}: {}", property.key, error);
        return false;
    }

    if (!refresh(error)) {
        error = "the setting was accepted but could not be verified: " + error;
        XV_WARN("could not verify {}: {}", property.key, error);
        return false;
    }

    XV_INFO("set {} on {}", property.key, did_);
    return true;
}

bool MiotClient::invoke(const MiotAction& action, std::string& error) {
    if (isMijiaV1(model_)) {
        const char* method = miioAction(action.key);
        if (method == nullptr) {
            error = "not available on this camera";
            return false;
        }
        const Json result = miioCall(account_, did_, method, Json::array(), error);
        if (!error.empty()) {
            XV_WARN("could not invoke {}: {}", action.key, error);
            return false;
        }
        XV_INFO("invoked {} on {}: {}", action.key, did_, result.dump());
        return true;
    }

    const Json response = Bridge::instance().call("miot.action", Json{
                                                                     {"user_id", account_.userId},
                                                                     {"region", account_.region},
                                                                     {"did", did_},
                                                                     {"siid", action.siid},
                                                                     {"aiid", action.aiid},
                                                                     {"in", Json::array()},
                                                                 });

    if (!responseOk(response)) {
        error = responseError(response);
        XV_WARN("could not invoke {}: {}", action.key, error);
        return false;
    }

    XV_INFO("invoked {} on {}", action.key, did_);
    return true;
}

bool MiotClient::refreshMiio(std::string& error) {
    Json names = Json::array();
    for (const auto& property : kMijiaV1Miio) {
        names.push_back(property.name);
    }

    const Json result = miioCall(account_, did_, "get_prop", names, error);
    if (!error.empty()) {
        return false;
    }
    if (!result.is_array() || result.size() != names.size()) {
        error = "the camera returned an unexpected property list";
        return false;
    }

    std::vector<MiotValue> values;
    values.reserve(result.size());
    for (size_t i = 0; i < result.size(); ++i) {
        const MiioProperty& property = kMijiaV1Miio[i];
        MiotValue value;
        value.siid = property.siid;
        value.piid = property.piid;
        value.value = miioToValue(property.kind, result[i]);
        value.present = !value.value.is_null();
        value.code = value.present ? 0 : -1;
        values.push_back(std::move(value));
    }

    // Card capacity: total, recordings and free space, as decimal strings in
    // bytes. Only worth a second call when there is a card to ask about.
    const auto card = std::find_if(values.begin(), values.end(),
                                   [](const MiotValue& v) { return v.siid == 4 && v.piid == 1; });
    const bool cardReady = card != values.end() && card->present && card->asInt() == 0;
    std::string storageError;
    const Json storage =
        cardReady ? miioCall(account_, did_, "sd_storge", Json::array(), storageError) : Json();
    const auto bytesAt = [&storage](size_t index) -> long long {
        if (!storage.is_array() || index >= storage.size() || !storage[index].is_string()) {
            return -1;
        }
        try {
            return std::stoll(storage[index].get<std::string>());
        } catch (const std::exception&) {
            return -1;
        }
    };
    const long long totalBytes = bytesAt(0);
    const long long freeBytes = bytesAt(2);
    const bool sized = totalBytes > 0 && freeBytes >= 0 && freeBytes <= totalBytes;
    for (const int piid : {2, 3, 4}) {
        MiotValue value;
        value.siid = 4;
        value.piid = piid;
        value.present = sized;
        value.code = sized ? 0 : -1;
        if (sized) {
            const long long bytes =
                piid == 2 ? totalBytes : piid == 3 ? freeBytes : totalBytes - freeBytes;
            value.value = static_cast<int>(bytes / 1024);
        }
        values.push_back(std::move(value));
    }

    std::string alarmError;
    Json alarm = miioCall(account_, did_, "getAlarmConfig", Json::array(), alarmError);
    const bool alarmKnown = alarm.is_array() && alarm.size() == kAlarmFields;
    if (!alarmKnown) {
        alarm = Json();
    }
    for (const int piid : {kAlarmModePiid, kAlarmAlertsPiid}) {
        MiotValue value;
        value.siid = kAlarmSiid;
        value.piid = piid;
        value.present = alarmKnown;
        value.code = alarmKnown ? 0 : -1;
        if (alarmKnown) {
            const Json& field = alarm[piid == kAlarmModePiid ? 0 : 6];
            value.value = field.is_number() && field.get<int>() != 0;
        }
        values.push_back(std::move(value));
    }

    {
        const std::scoped_lock lock(mutex_);
        values_ = std::move(values);
        alarm_ = std::move(alarm);
    }
    return true;
}

bool MiotClient::writeMiio(const MiotProperty& property, const Json& value, std::string& error) {
    if (property.siid == kAlarmSiid) {
        return writeAlarm(property.piid, value.is_boolean() && value.get<bool>(), error);
    }

    const MiioProperty* miio = miioProperty(property.siid, property.piid);
    if (miio == nullptr || miio->setter == nullptr) {
        error = "this setting cannot be changed";
        return false;
    }

    const Json result = miioCall(account_, did_, miio->setter,
                                 Json::array({miioFromValue(miio->kind, value)}), error);
    if (!error.empty()) {
        return false;
    }
    // The camera answers ["OK"], or 1 for set_motion_record.
    const bool accepted = (result.is_array() && !result.empty() && result[0] == "OK") ||
                          result == 1 || result == Json::array({1});
    if (!accepted) {
        error = "the camera refused the setting: " + result.dump();
        return false;
    }
    return true;
}

bool MiotClient::writeAlarm(int piid, bool on, std::string& error) {
    Json alarm;
    {
        const std::scoped_lock lock(mutex_);
        alarm = alarm_;
    }
    if (!alarm.is_array() || alarm.size() != kAlarmFields) {
        error = "the camera's alarm settings are not known yet";
        return false;
    }

    if (piid == kAlarmModePiid) {
        // What Mi Home sends: on is daytime hours with alerts, off keeps the
        // hours and stops alerts.
        alarm = on ? Json::array({2, 1, 8, 0, 20, 0, 1, alarm[7]})
                   : Json::array({0, 1, alarm[2], alarm[3], alarm[4], alarm[5], 0, alarm[7]});
    } else {
        alarm[6] = on ? 1 : 0;
    }

    // Mi Home only checks that the call succeeded; the read-back after the
    // write is what confirms the camera took it.
    const Json result = miioCall(account_, did_, "setAlarmConfig", alarm, error);
    if (!error.empty()) {
        return false;
    }
    XV_INFO("setAlarmConfig {} -> {}", alarm.dump(), result.dump());
    return true;
}

} // namespace xv
