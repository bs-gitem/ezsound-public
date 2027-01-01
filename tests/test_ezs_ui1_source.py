"""Source checks for the Effects and Public Mixer entry points. These do not start EZ Sound."""

import ast
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[1]
GUI = "engine/fxsound/Source/GUI"


def source(path):
    return (ROOT / path).read_text(encoding="utf-8")


def edition_source(path, *, personal=False):
    text = source(path)
    edition_script = ROOT / "scripts/edition.py"
    if not edition_script.is_file():
        if personal:
            raise unittest.SkipTest("Personal source is available only in the development tree")
        return text
    spec = spec_from_file_location("edition", edition_script)
    module = module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.strip(text, Path(path).suffix, personal)


class MixerUiSourceTests(unittest.TestCase):
    def test_both_effect_groups_share_a_fluid_panel(self):
        view = source(f"{GUI}/FxProView.cpp")
        self.assertIn("fx.add(effectsSide", view)
        self.assertIn("fx.add(settingsSide", view)
        self.assertIn("fx.setLayout", view)
        self.assertNotIn("flipButton", view)
        self.assertIn("fx.setMinimumFloatSize", view)
        console = source("src/EZConsole.h")
        self.assertIn("checkDockedEffects(*view)", console)
        self.assertIn("juce::Point<int>{835,640}, juce::Point<int>{1160,778}", console)
        self.assertIn("effects->isDetached() && view->checkEffectsLayout()", console)

    def test_public_enhancer_uses_the_width_without_constructing_a_pad_panel(self):
        view = edition_source(f"{GUI}/FxProView.cpp")
        header = edition_source(f"{GUI}/FxProView.h")
        workspace = edition_source(f"{GUI}/BJWorkspace.inc")
        for marker in ('"Sound pads"', "soundPads", 'action=="pad"', '{"pads", &pads}'):
            self.assertNotIn(marker, view + header + workspace)
        self.assertIn("if (narrow) {\n        fx.setBounds(bounds);", view)
        self.assertIn("bounds.removeFromRight(jmax(fxWidth, (bounds.getWidth() - gap) / 2))", view)
        self.assertIn("effectsSide.getRight()<settingsSide.getX()", view)
        console = edition_source("src/EZConsole.h")
        self.assertIn("juce::Point<int>{835,640}, juce::Point<int>{1160,778}, juce::Point<int>{1672,940}", console)
        self.assertIn("!pads && fx && eq && fx->isVisible() && eq->isVisible()", console)
        self.assertIn("eq->getRight() == content.getRight()", console)
        self.assertIn("fx->getRight() == content.getRight()", console)

    def test_public_legacy_pad_selection_has_no_audio_path(self):
        header = edition_source("engine/dsp/include/DfxDsp.h")
        processor = edition_source("engine/dsp/DfxDsp.cpp")
        self.assertNotIn("BJSoundPads", header)
        self.assertNotIn("pads_.", processor)
        self.assertIn("void selectSoundPad(int) {}", header)
        self.assertIn("int getSoundPad() const { return -1; }", header)
        console = edition_source("src/EZConsole.h")
        self.assertIn('legacy.getDynamicObject()->setProperty("sound_pad",names[i]);', console)
        self.assertIn("studio->restorePlaybackShape(legacy);", console)
        self.assertIn("controller.getSoundPad() != -1 || JSON::toString(studio->playbackShape(),true) != baseline", console)
        self.assertIn("if (!checkLegacyPadState(*view))", console)
        self.assertIn("headroom for ", console)

    def test_personal_keeps_the_pad_ui_and_processing(self):
        view = edition_source(f"{GUI}/FxProView.cpp", personal=True)
        header = edition_source(f"{GUI}/FxProView.h", personal=True)
        workspace = edition_source(f"{GUI}/BJWorkspace.inc", personal=True)
        processor = edition_source("engine/dsp/DfxDsp.cpp", personal=True)
        self.assertIn('pads{"Sound pads",300,92', header)
        self.assertIn('"Sub lift","Presence","Air","Radio","Underwater","Warmth"', view)
        self.assertIn('action=="pad"', workspace)
        self.assertIn("pads_.process(", processor)
        console = edition_source("src/EZConsole.h", personal=True)
        self.assertIn('expect(texts(byName(*view,"Sound pads"))==pads', console)
        self.assertIn("fx && eq && pads &&", console)
        self.assertIn("startupChoicesDeferred()", console)

    def test_public_settings_viewport_owns_the_full_document(self):
        console = edition_source("src/EZConsole.h")
        settings_path, = ROOT.glob("src/*/AppSettingsPage.h")
        settings = edition_source(settings_path.relative_to(ROOT))
        self.assertNotIn("settingsPageWidth", console)
        self.assertNotIn("appearanceOptions", console)
        self.assertNotIn("Use Start with Windows in Settings", settings)
        self.assertIn("appSettingsPage.setBounds(pageArea.withTrimmedTop", console)
        self.assertIn("appSettingsPage.setPublicControls(startWithWindows,themePicker,glass,characters,customizeAppearance);", console)
        self.assertIn("setScrollBarsShown(true, false);", settings)
        self.assertIn("documentHeight > getHeight() ? widthWithGutter : getWidth()", settings)
        self.assertIn("shortcutActions.removeFromRight(68)", settings)
        self.assertIn("place(*b, shortcutButton(layout, int(i)));", settings)
        self.assertIn("shortcutRow(layout, index).reduced(3).removeFromRight(roomy() ? 46 : 28)", settings)
        self.assertIn("columns && viewportHeight >= 740", settings)
        self.assertIn("shortcutsHeight - margin - startupCardHeight", settings)
        self.assertIn("ui::paintSurface(g, bounds.toFloat(), tokens.radiusLarge, ui::Level::panel, tokens);", settings)
        for size in ("835,640", "1160,778", "1920,1030", "2560,1030"):
            self.assertIn(f"Point<int>{{{size}}}", console.split("bool checkRoutingControls()", 1)[1])
        self.assertIn("appSettingsPage.usesColumns() != (size.x >= 1160) || !appSettingsPage.checkPublicLayout()", console)

    def test_public_title_raster_check_covers_both_pages_at_three_sizes(self):
        console = edition_source("src/EZConsole.h")
        check = console.split("bool checkPublicTitleTraces()", 1)[1].split("bool checkRenderCadence()", 1)[0]
        for size in ("835,640", "1160,778", "1920,1030"):
            self.assertIn(f"Point<int>{{{size}}}", check)
        self.assertIn("for (const auto pageIndex : {3,4})", check)
        self.assertIn("publicTitleBounds().expanded(1)", check)
        self.assertIn("art.getPixelAt(x,y) != tokens.window", check)
        self.assertIn("if (!traceVisible) return false;", check)
        self.assertIn("mixerTokens(),publicCircuitTop()", console)
        main = edition_source("engine/fxsound/Source/Main.cpp")
        self.assertIn("framed.checkPublicTitleTraces()", main)
        self.assertIn("c.checkPublicTitleTraces()", main)

    def test_public_playback_uses_the_toolbar_output_and_keeps_driver_status(self):
        studio = edition_source("src/DspStudioTab.h")
        view = edition_source(f"{GUI}/FxProView.cpp")
        self.assertNotIn("routing.add(endpoint_list_", view)
        self.assertIn("endpoint_list_.setVisible(false);", view)
        self.assertIn("Choose an output device to get started.", studio)
        self.assertIn('"The equalizer is off. Select the " + power.getButtonText().quoted() + " button to turn it on."', studio)
        self.assertIn('if (missingFxSound) text = installFxSound.statusText("FxSound is not installed.");', studio)
        self.assertIn("view->firstEffectsFit(scroller.getViewArea())", studio)
        self.assertIn("equalizerOutput.getX() == row.getX()", studio)
        self.assertNotIn("Open EZ Sound and choose Sound Enhancer", studio)

    def test_public_panel_picture_uses_only_sample_audio_data(self):
        console = edition_source("src/EZConsole.h")
        picture = console.split("inline int snapshot(String page)", 1)[1]
        fixture = console.split("void showPictureFixture", 1)[1].split("static bool holdAnalyzer", 1)[0]
        self.assertIn("Console c({},false);", picture)
        self.assertIn("c.showPictureFixture(page);", picture)
        self.assertNotIn("c.loaded()", picture)
        for app, channel in (("web browser", "browser"), ("music player", "music"),
                             ("racing game", "game"), ("voice chat", "chat")):
            self.assertIn(f'appRules.assign("{app}.exe","{channel}",false)', fixture)
            self.assertIn(f'{{"app":"{app}.exe","peak":0.', fixture)
        self.assertIn("studio->showPictureOutput()", fixture)
        self.assertIn('getEnvironmentVariable("EZSOUND_FIXTURE_GUIDE",{})', fixture)
        self.assertIn("guide.openAt(step-1)", fixture)
        self.assertEqual(console.count("showPictureFixture("), 2)

    def test_public_readme_has_release_and_issue_links_and_the_signing_notice(self):
        readme = source("public-docs/README.md")
        warning = readme.split("### Windows SmartScreen warning", 1)[1].split("## First use", 1)[0].strip()
        self.assertIn("[Code signing policy](#code-signing-policy)", warning)
        self.assertNotIn("SignPath Foundation", warning)
        policy = readme.split("## Code signing policy", 1)[1].split("## ", 1)[0]
        self.assertIn("EZ Sound is not signed yet. I plan to apply to SignPath Foundation for free code signing. "
                      "They decide if they accept it.", policy)
        self.assertIn("- Committer, reviewer and approver: [bs-gitem](https://github.com/bs-gitem)", policy)
        self.assertIn("- Privacy: This program will not transfer any information to other networked systems unless "
                      "specifically requested by the user or the person installing or operating it.", policy)
        self.assertIn("[Releases](https://github.com/bs-gitem/ezsound-public/releases)", readme)
        self.assertIn("[Issues](https://github.com/bs-gitem/ezsound-public/issues)", readme)
        self.assertNotIn("<!--", readme)

    def test_discovery_reads_the_existing_worker_snapshot(self):
        console = source("src/EZConsole.h")
        self.assertIn("auto snapshot=publicSessions->activeApps()", console)
        self.assertIn("appView.setActivity(*snapshot)", console)
        self.assertEqual(console.count("make_unique<ezmix::WindowsSessionVolume>"), 1)
        worker = source("src/mix/WindowsSessionVolume.h")
        sampling = worker.split("ActiveApps sampleApps() {", 1)[1].split("private:", 1)[0]
        for command in ("applyBatch(", "SetMute(", "SetMasterVolume(", "EnumAudioEndpoints("):
            self.assertNotIn(command, sampling)
        self.assertIn("state == AudioSessionStateInactive", sampling)
        self.assertIn("item.info.systemSounds", sampling)
        self.assertIn("GetPeakValue", sampling)
        self.assertIn("return sessions.at(key).sample", sampling)

    def test_assignment_checks_cover_activity_and_the_shared_move(self):
        view = source("src/AppAssignmentsView.h")
        for marker in (
            'addActiveApp(playing, "sample.exe", {}, .25f)',
            'addActiveApp(playing, "sample.exe", {}, .75f)',
            "view.apps.size() == 1",
            'row->data.name == "Sample"',
            'view.dropApp("ezsound-app:sample.exe", gameIndex)',
            "view.apps.size() == 0 && idle && !idle->data.active",
            'row->data.channel == "game" && live && live->data.active',
            'reloaded.channelOf("sample.exe") == "music"',
        ):
            self.assertIn(marker, view)
        console = source("src/EZConsole.h")
        self.assertIn("apps::AssignmentsView::uiCheck()", console)
        self.assertIn("personalUi().getMeter().litCount(0)>0", console)
        self.assertIn("onAppDrop=[this,i]", console)
        self.assertIn('key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey', view)
        acceptance = source("tests/public/run_public.py")
        self.assertIn('case.ui.press("{DOWN}{ENTER}")', acceptance)
        self.assertIn('row["channel"] == "browser"', acceptance)

    def test_mixer_and_sound_enhancer_have_separate_startup_restore_paths(self):
        console = source("src/EZConsole.h")
        for marker in (
            "if (models.load(viewFolder()))",
            'app.models.profiles.selectedId()!="held-profile"',
            "if (saved.level) levels[i][MuteModel::personal]=*saved.level;",
            "if (saved.mute) muted[i][MuteModel::personal]=*saved.mute;",
            "studio->ensureView();",
        ):
            self.assertIn(marker, console)
        self.assertIn('!next.profiles.load(text("profiles"))', source("src/EZMixerModels.h"))
        self.assertIn("controller.initModelOnly();", source("src/DspStudioTab.h"))
        controller = source(f"{GUI}/FxController.cpp")
        self.assertIn('setPreset(settings_.getString("preset"), false);', controller)
        self.assertIn('settings_.setString("preset", preset.name);', controller)

    def test_page_selection_keeps_the_guide_in_front_without_taking_focus(self):
        console = edition_source("src/EZConsole.h")
        selection = console.split("void selectPage(int i)", 1)[1].split("void setPublicRailNames()", 1)[0]
        front = selection.index("if (guide.isVisible()) guide.toFront(false);")
        self.assertLess(selection.index("openStudio();"), front)
        self.assertLess(selection.index("refreshEntries();resized();repaint();"), front)
        self.assertLess(selection.rindex("pageMotion.show("), front)
        self.assertIn("addChildComponent(guide);", console)
        self.assertIn("setInterceptsMouseClicks(false, true);", source("src/FirstStartGuide.h"))

    def test_guide_shares_window_tab_order_and_restores_focus(self):
        guide = source("src/FirstStartGuide.h")
        self.assertNotIn("keyboardFocusContainer", guide)
        self.assertNotIn("FocusChangeListener", guide)
        self.assertIn("for (auto* button : {&next, &done, &back, &skip})", guide)
        self.assertIn("button->setExplicitFocusOrder(++order);", guide)
        self.assertIn("returnFocus = juce::Component::getCurrentlyFocusedComponent();", guide)
        for button in ("done", "skip"):
            self.assertIn(f"{button}.onClick = [this] {{ close(); }};", guide)
        close = guide.split("void close()", 1)[1].split("void focusPrimary()", 1)[0]
        self.assertLess(close.index("setVisible(false);"), close.index("to->grabKeyboardFocus();"))
        self.assertLess(close.index("if (onClosed) onClosed();"), close.index("to->grabKeyboardFocus();"))
        self.assertIn("if (to->hasKeyboardFocus(true)) return;", close)
        self.assertIn("if (focusHome) focusHome();", close)
        console = edition_source("src/EZConsole.h")
        self.assertIn("guide.setExplicitFocusOrder(3);", console)
        self.assertIn("railView.button(page).grabKeyboardFocus();", console)
        self.assertIn("select Move to on the app's row", guide)

    def test_strict_offline_is_checked_only_for_test_modes(self):
        for personal in (False, True):
            with self.subTest(personal=personal):
                console = edition_source("src/EZConsole.h", personal=personal)
                helper = console.split("inline bool strictOffline()", 1)[1].split("\n}", 1)[0]
                self.assertIn("JUCEApplicationBase::getCommandLineParameterArray()", helper)
                self.assertIn("return check &&", helper)
                self.assertEqual(console.count('"EZSOUND_STRICT_OFFLINE"'), 1)
                self.assertEqual(set(re.findall(r'mode == "([^"]+)"', helper)),
                                 {"--mixer", "--startup-check", "--self-test", "--isolated-panel-window", "--minimized"})
                self.assertIn('(mode == "--minimized" && args[1] == "--isolated-panel-window")', helper)
                self.assertIn("discoverAudio(readAudio && !strictOffline())", console)
                self.assertIn("if (strictOffline()) {\n            startWithWindows.setEnabled(false);", console)

    def test_public_review_omits_the_personal_dsp_control_check(self):
        for personal in (False, True):
            with self.subTest(personal=personal):
                review = ast.parse(edition_source("tests/run_review.py", personal=personal))
                native = next(node.value for node in review.body
                              if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name)
                              and node.targets[0].id == "NATIVE")
                names = ast.literal_eval(native)
                self.assertEqual("dsp-control-check" in names, personal)
                self.assertIn("rack-check", names)
                self.assertIn("rack-link-check", names)

    def test_guide_starts_with_play_and_drag(self):
        guide = source("src/FirstStartGuide.h")
        self.assertIn("Play sound in an app.", guide)
        self.assertIn('Drag the app to the " + first + " channel', guide)
        self.assertNotIn(".exe", guide.casefold())
        self.assertIn("stepCount = 5", guide)
        self.assertIn("setInterceptsMouseClicks(false, true)", guide)
        self.assertIn("Rail::enhancer);", source("src/EZConsole.h"))
        for caption, path in (
            ("Install the FxSound driver", "src/EqualizerDriverSetup.h"),
            ("Choose output", "src/EqualizerOutput.h"),
            ("Equalizer off", "src/DspStudioTab.h"),
            ("Playback", f"{GUI}/FxProView.h"),
        ):
            self.assertIn(caption, guide)
            self.assertIn(f'"{caption}"', source(path))
        self.assertIn("juce::String(showGuideText)", guide)
        for path in ("tests/public/run_public.py", "tests/public/windows_fixtures.py"):
            ast.parse(source(path), filename=path)


if __name__ == "__main__":
    unittest.main()
