#pragma once
#include <JuceHeader.h>
#include <map>
#include <memory>
#include <vector>
#include "GUI/FxController.h"
#include "DspStudioTab.h"
#include "EZEdition.h"

// Job 12: set DSP presets and effects in the running EZ Sound window with no clicks.
//   ezSound.exe --mixer dsp-set status
//   ezSound.exe --mixer dsp-set power true
//   ezSound.exe --mixer dsp-set preset "Bass Boosted"
//   ezSound.exe --mixer dsp-set effect bass 8      (clarity ambience surround dynamicboost bass: 0 to 10)
//   ezSound.exe --mixer dsp-set eq master_gain 2   (also band <n> <dB>, output <name>)
//   ezSound.exe --mixer dsp-set edit flat       (also undo, compare, curve, faders)
// The CLI writes a request file. The window (Console timer) answers it with the same code the studio
// controls use (FxController::applyStudioDataAction). The reply is the studio status JSON.
//   ezSound.exe --mixer dsp-set relay_output personal "<name>|Off" --approved   (also mic)
//   ezSound.exe --mixer dsp-set controller true --approved   (false releases; replies when settled, 20 s at most)
//   ezSound.exe --mixer dsp-set quit
namespace ez::dspcontrol {
// EZ_DSP_CONTROL_DIR moves the request folder. Tests use it so a running EZ Sound window never answers a test.
inline File folder() {
    const auto over = SystemStats::getEnvironmentVariable("EZ_DSP_CONTROL_DIR", "");
    return over.isNotEmpty() ? File(over) : FxController::getStatusFile().getSiblingFile("DspControl");
}

inline bool requiresApproval(const String& action, const var& value) {
    return action=="output" || action=="relay_output" ||
        ((action=="power" || action=="controller") && value.isBool() && bool(value));
}
inline var parseValue(const String& text) {
    if (text == "true") return var(true);
    if (text == "false") return var(false);
    if (text.containsOnly("-.0123456789") && text.containsAnyOf("0123456789")) return var(text.getDoubleValue());
    return var(text);
}

// CLI side. args = the words after `dsp-set`. Prints the reply JSON. 0 = done, 2 = refused, 3 = no window answered.
inline int command(StringArray args) {
    const bool approved=!args.isEmpty() && args[args.size()-1]=="--approved";
    if (approved) args.remove(args.size()-1);
    if (args.isEmpty() || args.size() > 3) {
        std::fprintf(stderr, "Expected: dsp-set <action> [target] [value] [--approved]\n");
        return 2;
    }
    const var request(new DynamicObject());
    auto* req=request.getDynamicObject();
    req->setProperty("action", args[0]);
    if (args.size() == 2) {
        if (args[0] == "edit") req->setProperty("target", args[1]);
        else req->setProperty("value", parseValue(args[1]));
    }
    if (args.size() == 3) { req->setProperty("target", args[1]); req->setProperty("value", parseValue(args[2])); }
    if (requiresApproval(args[0],req->getProperty("value")) && !approved) {

        std::fputs("{\"ok\":false,\"error_code\":\"approval_required\","
                   "\"error\":\"Operator approval is required before making this change\"}\n",stdout);
        return 2;
    }
    req->setProperty("approved",approved);
    folder().createDirectory();
    const auto id = Uuid().toDashedString().removeCharacters("-");
    req->setProperty("nonce", id);
    req->setProperty("issued_at_ms", Time::currentTimeMillis());
    const auto input = folder().getChildFile(id + ".request.json"), output = folder().getChildFile(id + ".reply.json");
    if (!input.replaceWithText(JSON::toString(request))) { std::fprintf(stderr, "Could not write the request\n"); return 3; }
    const bool asksForConsent = requiresApproval(args[0],req->getProperty("value"));
    const bool slow = asksForConsent || args[0]=="controller";
    const auto until = Time::getMillisecondCounter() + (slow ? 32000 : 6000);
    while (!output.existsAsFile() && Time::getMillisecondCounter() < until) Thread::sleep(40);
    if (!output.existsAsFile()) {
        input.deleteFile();
        std::fprintf(stderr, "EZ Sound did not answer the request before its deadline.\n");
        return 3;
    }
    Thread::sleep(40);
    const auto text = output.loadFileAsString();
    output.deleteFile();
    std::fputs(text.toRawUTF8(), stdout);
    return bool(JSON::parse(text).getProperty("ok", false)) ? 0 : 2;
}
}
