#include <cassert>
#include <string_view>
#include <vector>

#include "cloud/Miot.h"

namespace {

const xv::MiotProperty* property(const std::vector<xv::MiotProperty>& properties,
                                 std::string_view key) {
    for (const auto& candidate : properties) {
        if (key == candidate.key) {
            return &candidate;
        }
    }
    return nullptr;
}

const xv::MiotAction* action(const std::vector<xv::MiotAction>& actions, std::string_view key) {
    for (const auto& candidate : actions) {
        if (key == candidate.key) {
            return &candidate;
        }
    }
    return nullptr;
}

} // namespace

int main() {
    using namespace xv;

    std::string error;
    assert(miotSetResultOk(
        Json{{"result", Json::array({Json{{"siid", 2}, {"piid", 3}, {"code", 0}}})}},
        2, 3, error));
    assert(!miotSetResultOk(
        Json{{"result", Json::array({Json{{"siid", 2}, {"piid", 3}, {"code", 23}}})}},
        2, 3, error));
    assert(error.find("23") != std::string::npos);
    assert(!miotSetResultOk(Json{{"result", Json::array()}}, 2, 3, error));

    const auto& c400 = cameraProperties("chuangmi.camera.039a04");
    const MiotProperty* c400Night = property(c400, "night-shot");
    assert(c400Night != nullptr && c400Night->siid == 2 && c400Night->piid == 3);
    const MiotProperty* c400Total = property(c400, "sd-total");
    assert(c400Total != nullptr && c400Total->siid == 4 && c400Total->piid == 2);
    assert(c400Total->unit == MiotUnit::Bytes);
    assert(property(c400, "baby-wake-switch")->siid == 7);
    assert(action(cameraActions("chuangmi.camera.039a04"), "sd-format")->aiid == 1);

    const auto& c500Cn = cameraProperties("mxiang.camera.c500cn");
    assert(property(c500Cn, "recording-mode")->piid == 7);
    assert(property(c500Cn, "sd-total")->siid == 4);
    assert(action(cameraActions("mxiang.camera.c500en"), "sd-format")->siid == 4);

    const auto& c500Pro = cameraProperties("chuangmi.camera.061a03");
    assert(isC500("chuangmi.camera.061a03"));
    assert(property(c500Pro, "recording-mode")->piid == 7);
    assert(property(c500Pro, "human-tracking")->piid == 11);
    assert(property(c500Pro, "sd-total")->siid == 4);
    assert(property(c500Pro, "cruise-mode")->siid == 11);
    assert(property(c500Pro, "motion-tracking") == nullptr);
    assert(action(cameraActions("chuangmi.camera.061a03"), "sd-format")->aiid == 1);

    const auto& c500Global = cameraProperties("mxiang.camera.c500os");
    assert(property(c500Global, "recording-mode")->piid == 11);
    assert(property(c500Global, "sd-total")->siid == 3);
    assert(property(c500Global, "human-detection")->piid == 6);
    assert(action(cameraActions("mxiang.camera.c500s"), "sd-format")->siid == 3);

    const auto& c500a = cameraProperties("xiaomi.camera.c500a");
    assert(property(c500a, "ai-detection-sensitivity")->piid == 28);

    const auto& cw501d = cameraProperties("isa.camera.cw501d");
    const MiotProperty* cw501dNight = property(cw501d, "night-shot");
    assert(cw501dNight != nullptr && cw501dNight->siid == 2 && cw501dNight->piid == 3);
    assert(cw501dNight->options.size() == 6);
    assert(cw501dNight->options[5].value == 5);
    assert(property(cw501d, "recording-mode")->options[0].label == std::string_view("Off"));
    const MiotProperty* cw501dSensitivity = property(cw501d, "detection-sensitivity");
    assert(cw501dSensitivity != nullptr && cw501dSensitivity->siid == 5 &&
           cw501dSensitivity->piid == 3);
    assert(cw501dSensitivity->options[0].value == 0);
    assert(property(cw501d, "box-dome-linkage")->siid == 2);
    assert(property(cw501d, "hl-filllight-switch")->siid == 21);
    assert(property(cw501d, "hl-filllight-lum")->piid == 2);
    assert(property(cw501d, "sd-total")->siid == 4);
    assert(property(cw501d, "box-switch") == nullptr);
    assert(action(cameraActions("isa.camera.cw501d"), "sd-format")->siid == 4);
    assert(property(cameraProperties("isa.camera.500dh"), "box-switch") != nullptr);

    const auto& c701Pro = cameraProperties("xiaomi.camera.083ae2");
    const auto* zoom = property(c701Pro, "zoom-ratio");
    assert(zoom && zoom->siid == 2 && zoom->piid == 21 && zoom->writable);
    assert(zoom->options.front().value == 10 && zoom->options.back().value == 90);
    assert(property(c701Pro, "night-shot")->options[0].label == std::string_view("On"));
    assert(property(c701Pro, "recording-mode")->options[0].label == std::string_view("Off"));
    assert(cameraActions("xiaomi.camera.083ae2").empty());

    {
        // The 2K Pro PTZ has its own table: night vision counts 0 as on, the
        // storage is in KB, and there is no pan-and-tilt service to list.
        const auto& pro = cameraProperties("chuangmi.camera.021a04");
        assert(!pro.empty());
        const MiotProperty* night = property(pro, "night-shot");
        assert(night != nullptr && night->siid == 2 && night->piid == 3);
        assert(night->options.size() == 3 && night->options[0].value == 0 &&
               std::string_view(night->options[0].label) == "On");
        const MiotProperty* total = property(pro, "sd-total");
        assert(total != nullptr && total->unit == MiotUnit::Kibibytes);
        assert(property(pro, "hl-get-location") == nullptr);
        assert(action(cameraActions("chuangmi.camera.021a04"), "sd-format") != nullptr);
    }

    {
        // mijia.camera.v1 (local build): miio-backed table, night vision 0 is
        // auto, restart is its only action and there is no pan and tilt.
        const auto& v1 = cameraProperties("mijia.camera.v1");
        assert(!v1.empty());
        const MiotProperty* night = property(v1, "night-shot");
        assert(night != nullptr && night->options.size() == 3 &&
               std::string_view(night->options[0].label) == "Auto");
        assert(property(v1, "hl-get-location") == nullptr);
        const MiotProperty* total = property(v1, "sd-total");
        assert(total != nullptr && total->unit == MiotUnit::Kibibytes);
        assert(property(v1, "sd-free") != nullptr);
        assert(property(v1, "motion-detection") != nullptr && property(v1, "motion-alerts") != nullptr);
        assert(property(v1, "band-nearby") != nullptr);
        assert(cameraActions("mijia.camera.v1").size() == 3);
        assert(action(cameraActions("mijia.camera.v1"), "sd-format")->destructive);
        assert(action(cameraActions("mijia.camera.v1"), "restart-device") != nullptr);
    }

    assert(xv::miotTruthy(xv::Json(true)) && !xv::miotTruthy(xv::Json(false)));
    assert(xv::miotTruthy(xv::Json(1)) && !xv::miotTruthy(xv::Json(0)));
    assert(xv::miotTruthy(xv::Json("true")) && !xv::miotTruthy(xv::Json("false")));
    assert(!xv::miotTruthy(xv::Json()));
    assert((xv::MiotValue{2, 1, true, 0, xv::Json(1)}.asBool()));

    {
        // The EC6 Dual Pro has its own table: night vision counts 0 as auto,
        // the card is siid 3, and each lens has a power switch in siid 20.
        const auto& ec6 = cameraProperties("chuangmi.camera.068ac1");
        assert(!ec6.empty());
        const MiotProperty* night = property(ec6, "night-shot");
        assert(night != nullptr && night->siid == 2 && night->piid == 3);
        assert(night->options.size() == 3 && night->options[0].value == 0 &&
               std::string_view(night->options[0].label) == "Auto");
        assert(property(ec6, "sd-total")->siid == 3);
        assert(property(ec6, "dome-switch")->siid == 20 && property(ec6, "dome-switch")->piid == 5);
        assert(property(ec6, "box-switch")->piid == 4);
        assert(property(ec6, "on")->siid == 2 && property(ec6, "motion-detection")->siid == 5);
        const MiotAction* calibrate = action(cameraActions("chuangmi.camera.068ac1"), "ptz-calibrate");
        assert(calibrate != nullptr && calibrate->siid == 2 && calibrate->aiid == 3);
        assert(action(cameraActions("chuangmi.camera.068ac1"), "sd-format")->siid == 3);
    }

    {
        // The Loock lock has a table of its own, so settings no longer send the
        // cloud an empty property list. Its 7.1 records people at the door, so
        // it must not be the "on" key the live view pad treats as camera power.
        const auto& lock = cameraProperties("loock.lock.fcl201");
        assert(!lock.empty());
        assert(property(lock, "on") == nullptr && property(lock, "motion-detection") == nullptr);
        const MiotProperty* appear = property(lock, "appear-recording");
        assert(appear != nullptr && appear->siid == 7 && appear->piid == 1);
        assert(property(lock, "appear-delay")->siid == 11 && property(lock, "appear-delay")->piid == 5);
        assert(property(lock, "eco")->siid == 7 && property(lock, "eco")->piid == 6);
        assert(property(lock, "main-battery")->siid == 10 && !property(lock, "main-battery")->writable);
        assert(property(lock, "main-battery")->unit == MiotUnit::Percent);
        assert(property(lock, "recording-start")->type == MiotType::Time &&
               property(lock, "live-view-end")->type == MiotType::Time);
        const MiotProperty* night = property(lock, "night-shot");
        assert(night != nullptr && night->siid == 7 && night->piid == 3 && night->options[0].value == 0 &&
               std::string_view(night->options[0].label) == "Auto");
        assert(cameraActions("loock.lock.fcl201").empty());
    }

    {
        // The EC3 has the 2K Pro's numbering without its tracking, and does
        // list its card status.
        const auto& ec3 = cameraProperties("chuangmi.camera.025b02");
        const MiotProperty* night = property(ec3, "night-shot");
        assert(night != nullptr && night->siid == 2 && night->piid == 3);
        assert(std::string_view(night->options[0].label) == "On");
        const MiotProperty* status = property(ec3, "sd-status");
        assert(status != nullptr && status->siid == 4 && status->piid == 1 && !status->writable);
        assert(property(ec3, "motion-tracking") == nullptr);
        assert(property(ec3, "bluetooth-switch") == nullptr);
        const MiotAction* format = action(cameraActions("chuangmi.camera.025b02"), "sd-format");
        assert(format != nullptr && format->siid == 4 && format->aiid == 1);
    }

    assert(cameraProperties("xiaomi.camera.unverified").empty());
    assert(cameraActions("xiaomi.camera.unverified").empty());
    return 0;
}