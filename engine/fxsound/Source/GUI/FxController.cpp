#include "../EZEdition.h"
#include "EZPresets.h"
/*
FxSound
Copyright (C) 2025  FxSound LLC

Contributors:
	www.theremino.com (2025)

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "FxController.h"
#include "../DataFolder.h"
#include "FxMainWindow.h"
#include "FxSystemTrayView.h"
#include "FxMessage.h"
#include "../Utils/SysInfo/SysInfo.h"
#include <iostream>
#include <cstdio>
#include "../EZRouteCheck.h"
#include "ezRouteTrace.h"
#include "BJControl.inc"
#include <algorithm>

// EZS-002: the EZ Sound window process has no JUCEApplication. Quit only when one exists.
static void ezRequestQuit()
{
	if (auto* app = JUCEApplication::getInstance())
		app->systemRequestedQuit();
}

namespace
{
	ez::endpoint::Candidate playbackCandidate(const SoundDevice& device)
	{
		return {device.pwszID.c_str(), device.deviceFriendlyName.c_str(), device.isActive,
			device.isDFXDevice, device.isRealDevice && device.deviceNumChannel >= 2};
	}
}


FxController::FxController() : message_window_(L"ezSoundHotkeys", (WNDPROC)eventCallback)
{
	dfx_enabled_ = true;
	authenticated_ = true;
	minimize_tip_ = true;

	output_changed_ = false;
	playback_device_available_ = true;
	powerNotify_ = nullptr;
	unregister_suspend_resume_notification_ = nullptr;

	output_device_name_ = L"";

	audio_process_time_ = 0;
	audio_process_on_counter_ = 0;
	audio_process_off_counter_ = 0;
	audio_process_on_ = false;

	audio_process_start_time_ = -1LL;

	preset_dirty_ = false;
	auto_save_counter_ = 0;

	main_window_ = nullptr;
	audio_passthru_ = nullptr;

	file_logger_.reset(::ezs::dataFolderIsRedirected() ? new FileLogger(::ezs::engineDataFolder().getChildFile("fxsound.log"), L"FxSound logs") : FileLogger::createDefaultAppLogger(L"EZ Sound", L"fxsound.log", L"FxSound logs"));
	logMessage("v" + String(ProjectInfo::versionString)); // EZS-002: no JUCEApplication in the window process
	logMessage(SystemStats::getOperatingSystemName());
	const auto settingsProblem = settings_.loadProblem();
	if (settingsProblem.isNotEmpty())
	{
		logMessage(settingsProblem);
		// Posted, not modal: no start and no check mode waits on it.
		MessageManager::callAsync([settingsProblem] { AlertWindow::showMessageBoxAsync(AlertWindow::WarningIcon, "EZ Sound", settingsProblem); });
	}

	SYSTEM_INFO sys_info;
	GetNativeSystemInfo(&sys_info);
	if (sys_info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_INTEL)
	{
		logMessage(String("x86"));
	}
	else if (sys_info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64)
	{
		logMessage(String("x64"));
	}
	else if (sys_info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64)
	{
		logMessage(String("ARM64"));
	}

	auto view = settings_.getInt("view");
	if (view <= 0 || view > 2)
	{
		view_ = ViewType::Pro;
	}
	else
	{
		view_ = static_cast<ViewType>(view);
	}
	// B12: global shortcuts belong to the shortcut layer (EZHotkeySettings.h). The controller only runs DSP actions.
	FxModel::getModel().setMenuClicked(settings_.getBool("menu_clicked"));

	always_on_top_ = settings_.getBool("always_on_top");
	hide_help_tooltips_ = settings_.getBool("hide_help_tooltips");
	hide_notifications_ = settings_.getBool("hide_notifications");
	auto_updates_ = settings_.getBool("automatic_updates", true);
	max_user_presets_ = settings_.getInt("max_user_presets");
	if (max_user_presets_ < 10 || max_user_presets_ > 120)
	{
		settings_.setInt("max_user_presets", 120);
		max_user_presets_ = 120;
	}

	SetWindowLongPtr(message_window_.getHandle(), GWLP_USERDATA, (LONG_PTR)this);

	session_id_ = 0;
	ProcessIdToSessionId(GetCurrentProcessId(), &session_id_);
	WTSRegisterSessionNotification(message_window_.getHandle(), NOTIFY_FOR_THIS_SESSION);
}

FxController::~FxController()
{
	if (powerNotify_ != nullptr && unregister_suspend_resume_notification_ != nullptr)
	{
		unregister_suspend_resume_notification_(powerNotify_);
		powerNotify_ = nullptr;
	}
	stopTimer();
	WTSUnRegisterSessionNotification(message_window_.getHandle());
}


File FxController::getStatusFile()
{
	return ::ezs::engineDataFolder().getChildFile("status.json");
}

var FxController::studioStatus()
{
	auto& model = FxModel::getModel();

	auto* settings = new DynamicObject();
	settings->setProperty("version", ProjectInfo::versionString);
	settings->setProperty("power", model.getPowerState());

	Array<var> built_in_presets, user_presets;
	for (int i = 0; i < model.getPresetCount(); i++)
	{
		auto preset = model.getPreset(i);

		auto* preset_obj = new DynamicObject();
		preset_obj->setProperty("name", preset.name);
		preset_obj->setProperty("modified", preset.modified);

		if (preset.type == FxModel::PresetType::UserPreset)
			user_presets.add(var(preset_obj));
		else
			built_in_presets.add(var(preset_obj));
	}

	auto* presets_obj = new DynamicObject();
	presets_obj->setProperty("built_in", built_in_presets);
	presets_obj->setProperty("user_defined", user_presets);
	settings->setProperty("presets", var(presets_obj));
	settings->setProperty("selected_preset", model.getPreset(model.getSelectedPreset()).name);

	Array<var> output_devices;
	for (const auto& device : active_output_devices_)
		output_devices.add(String(device.deviceFriendlyName.c_str()));
	settings->setProperty("output_devices", output_devices);
	settings->setProperty("selected_output", getOutputName());
	settings->setProperty("selected_output_id", String(model.getSelectedOutput().pwszID.c_str()));
	settings->setProperty("output_error", output_error_);

	Array<var> bands;
	for (int i = 0; i < getNumEqBands(); i++)
	{
		auto* band_obj = new DynamicObject();
		band_obj->setProperty("index", i);
		band_obj->setProperty("frequency", getEqBandFrequency(i));
		band_obj->setProperty("gain", getEqBandBoostCut(i));
		bands.add(var(band_obj));
	}

	auto* eq_obj = new DynamicObject();
	eq_obj->setProperty("num_bands", getNumEqBands());
	eq_obj->setProperty("master_gain", getMasterGain());
	eq_obj->setProperty("volume_leveling", getVolumeLeveling());
	eq_obj->setProperty("filter_q", getFilterQ());
	eq_obj->setProperty("balance", getBalance());
	eq_obj->setProperty("bands", bands);
	settings->setProperty("equalizer", var(eq_obj));

	auto* effects_obj = new DynamicObject();
	effects_obj->setProperty("clarity", getEffectValue(FxEffects::Fidelity) * 10.0f);
	effects_obj->setProperty("ambience", getEffectValue(FxEffects::Ambience) * 10.0f);
	effects_obj->setProperty("surround", getEffectValue(FxEffects::Surround) * 10.0f);
	effects_obj->setProperty("dynamicboost", getEffectValue(FxEffects::DynamicBoost) * 10.0f);
	effects_obj->setProperty("bass", getEffectValue(FxEffects::Bass) * 10.0f);
	settings->setProperty("effects", var(effects_obj));

	return var(settings);
}

bool FxController::init(FxMainWindow* main_window, FxSystemTrayView* system_tray_view, AudioPassthru* audio_passthru)
{
	if (!isTimerRunning())
	{
        if (!relayDspGate_.tryStartNormalEngine()) return false;
        struct Reservation {
            ez::RelayDspGate& gate;
            bool retained = false;
            ~Reservation() { if (!retained) gate.setNormalEngine(false); }
        } reservation{relayDspGate_};
		// Check for the driver before the audio bridge can change the Windows route.
		engine_start_error_ = EngineStartError::unavailable;
		const auto route = ez::route::snapshot();
		if (!route.ok)
			return false;
		const auto isFxSound = [](const ez::route::Endpoint& endpoint) {
			return endpoint.driver == ez::endpoint::Driver::fxSound;
		};
		const auto device = std::find_if(route.endpoints.begin(), route.endpoints.end(), isFxSound);
		if (device == route.endpoints.end())
		{
			engine_start_error_ = EngineStartError::missingFxSound;
			return false;
		}
		if (std::none_of(device, route.endpoints.end(), [&](const ez::route::Endpoint& endpoint) {
				return endpoint.active && isFxSound(endpoint);
			}) || audio_passthru->init() != 0)
			return false;

		auto devices = audio_passthru->getSoundDevices(false);
		if (std::none_of(devices.begin(), devices.end(), [](const SoundDevice& device) {
				return device.isActive && device.isDFXDevice;
			}))
			return false;
		engine_start_error_ = EngineStartError::none;
		main_window_ = main_window;
		audio_passthru_ = audio_passthru;
		system_tray_view_ = system_tray_view;

        reservation.retained = true;
		auto app_version = String(ProjectInfo::versionString);
		auto prev_version = settings_.getString("version");
		if (prev_version != app_version)
		{
			// Preserve the original application's DSP settings.


			settings_.setString("version", app_version);
			settings_.setBool("run_minimized", false);
		}

		if (audio_passthru_ != nullptr) audio_passthru_->setDspProcessingModule(dfx_dsp_);
		output_devices_ = std::move(devices);
		initOutputs(output_devices_);


		audio_passthru_->registerCallback(this);

		auto path = ::ezs::userPresetsFolder();
		if (!path.exists())
		{
			path.createDirectory();
		}

		setPowerState(settings_.getBool("power"));

		initPresets();

		auto preset_name = settings_.getString("preset");
		const auto startupMasterGain=getMasterGain();
		const auto startupLeveling=getVolumeLeveling();
		setPreset(preset_name);
		setMasterGain(startupMasterGain);
		setVolumeLeveling(startupLeveling);

		showView();

		auto theme_mode = settings_.getInt("theme_mode", 0);
		if (theme_mode < 0 || theme_mode >= static_cast<int>(FxThemeMode::NumModes))
		{
			theme_mode = 0;
		}
		if (FxTheme::getThemeMode() != static_cast<FxThemeMode>(theme_mode))
		{
			FxTheme::setThemeMode(static_cast<FxThemeMode>(theme_mode));
			if (main_window_ != nullptr) main_window_->sendLookAndFeelChange();

			auto* theme = dynamic_cast<FxTheme*>(&LookAndFeel::getDefaultLookAndFeel());
			if (theme != nullptr)
			{
				theme->loadFont(language_);
			}
		}

		survey_tip_ = !settings_.getBool("survey_displayed");

		if (!settings_.getBool("run_minimized"))
		{
			showMainWindow();
		}
		else
		{
			hideMainWindow();
		}

		auto power = FxModel::getModel().getPowerState();
		if (main_window_ != nullptr) main_window_->setIcon(power, false);
		if (system_tray_view_ != nullptr) system_tray_view_->setStatus(power, false);

		HMODULE user32_module = GetModuleHandleW(L"user32.dll");
		if (user32_module != nullptr && powerNotify_ == nullptr)
		{
			auto register_suspend_resume_notification = reinterpret_cast<RegisterSuspendResumeNotificationFunc>(
				GetProcAddress(user32_module, "RegisterSuspendResumeNotification"));
			unregister_suspend_resume_notification_ = reinterpret_cast<UnregisterSuspendResumeNotificationFunc>(
				GetProcAddress(user32_module, "UnregisterSuspendResumeNotification"));

			if (register_suspend_resume_notification != nullptr && unregister_suspend_resume_notification_ != nullptr)
			{
				powerNotify_ = register_suspend_resume_notification(message_window_.getHandle(), DEVICE_NOTIFY_WINDOW_HANDLE);
			}
		}
	}
	return true;
}

// EZS-002: load the presets into the DSP model with no audio engine, so the DSP tab can show them while power is off.
void FxController::initModelOnly()
{
	if (audio_passthru_ != nullptr || FxModel::getModel().getPresetCount() > 0)
		return;
	initPresets();
	const auto startupMasterGain = getMasterGain();
	const auto startupLeveling = getVolumeLeveling();
	setPreset(settings_.getString("preset"), false);
	setMasterGain(startupMasterGain);
	setVolumeLeveling(startupLeveling);
}

// EZS-002: the DSP tab calls this before it destroys its audio engine. The DSP model stays loaded.
void FxController::detachEngine()
{
	stopTimer();
	if (audio_passthru_ != nullptr)
		audio_passthru_->registerCallback(nullptr);
	autoSaveModifiedPreset();
	dfx_dsp_->powerOn(false);
	FxModel::getModel().setPowerState(false);
	audio_process_on_ = false;
	audio_passthru_ = nullptr;
}

void FxController::normalEngineStopped()
{
    // A worker that AudioPassthru cannot join retains its DSP reference.
    if (audio_passthru_ != nullptr || dfx_dsp_.use_count() != 1) return;
    relayDspGate_.setNormalEngine(false);
}

ez::RelayDspSettings FxController::relaySettings() const
{
    jassert(MessageManager::getInstance()->isThisTheMessageThread());
    ez::RelayDspSettings snapshot;
    const auto lock = relayDspGate_.controlLockIfRelay();
    if (!lock) return snapshot;
    // Preset loading and DfxDsp's EQ use this
    // same REG_SZ default value, including the default of on for a missing key.
    const auto eqKey = std::wstring(ez::registry::currentUserRoot()) +
        L"\\ezSoundDSP\\13\\23\\LASTUSED_DFXP\\EQ\\on";
    wchar_t eq[32]{};
    DWORD bytes = sizeof(eq);
    if (RegGetValueW(HKEY_CURRENT_USER, eqKey.c_str(), nullptr, RRF_RT_REG_SZ,
                     nullptr, eq, &bytes) == ERROR_SUCCESS)
        snapshot.eqOn = std::wcscmp(eq, L"0") != 0;
    snapshot.power = dfx_dsp_->isPowerOn();
    snapshot.bandCount = dfx_dsp_->getNumEqBands();
    if (snapshot.bandCount < 1 || snapshot.bandCount > ez::dsp::Settings::maxBands)
        return snapshot;
    for (int band = 0; band < snapshot.bandCount; ++band)
        snapshot.bands[band] = {dfx_dsp_->getEqBandFrequency(band), dfx_dsp_->getEqBandBoostCut(band)};
    static_assert(DfxDsp::NumEffects == ez::RelayDspSettings{}.effects.size());
    // Personal only initializes these values when a preset or a setter supplies them.
    for (int effect = 0; effect < DfxDsp::NumEffects; ++effect)
            snapshot.effects[effect] = 10 * dfx_dsp_->getEffectValue(static_cast<DfxDsp::Effect>(effect));
    snapshot.balance = dfx_dsp_->getBalance();
    snapshot.normalization = dfx_dsp_->getNormalization();
    snapshot.leveling = dfx_dsp_->getVolumeLeveling();
    snapshot.masterGain = dfx_dsp_->getMasterGain();
    snapshot.filterQ = dfx_dsp_->getFilterQ();
    snapshot.soundPad = dfx_dsp_->getSoundPad();
    return snapshot;
}

String FxController::getAutoSavePath() const
{
    if (SystemStats::getEnvironmentVariable("EZSOUND_TEST_DSP_MODEL", {}) == "1") {
        const auto fixture = SystemStats::getEnvironmentVariable("EZ_DSP_CONTROL_DIR", {});
        jassert(File::isAbsolutePath(fixture));
        return File(fixture).getChildFile("AutoSave").getFullPathName();
    }
	return ::ezs::autoSaveFolder().getFullPathName();
}

String FxController::getAutoSavePresetPath(const String& preset_name) const
{
	return getAutoSavePath() + L"\\" + preset_name + ".fac";
}

bool FxController::autoSavePreset(int preset_index)
{
	ScopedLock lock(save_lock_);

	auto preset = FxModel::getModel().getPreset(preset_index);
	const auto folder = File(getAutoSavePath());
	if (preset.name.isEmpty() || !folder.createDirectory() ||
		dfx_dsp_->savePreset(preset.name.toWideCharPointer(), folder.getFullPathName().toWideCharPointer()) != 0)
		return false;

	preset_dirty_ = false;
	auto_save_counter_ = 0;
	return true;
}

void FxController::deleteAutoSavedPreset(const String& preset_name)
{
	File auto_save_file(getAutoSavePresetPath(preset_name));
	if (auto_save_file.existsAsFile())
		auto_save_file.deleteFile();

	preset_dirty_ = false;
	auto_save_counter_ = 0;
}

void FxController::initPresets()
{
	Array<FxModel::Preset> presets;
	auto working_dir = File::getSpecialLocation(File::currentExecutableFile).getParentDirectory(); // EZS-002: the window process keeps its own working directory
	FileSearchPath preset_search_path(File::addTrailingSeparator(working_dir.getFullPathName()) + L"Factsoft");
	auto app_preset_paths = preset_search_path.findChildFiles(File::findFiles, false, "*.fac");
	for (auto path : app_preset_paths)
	{
		if (EZPresets::isStaleShipped(path)) continue;
		auto preset_info = dfx_dsp_->getPresetInfo(path.getFullPathName().toWideCharPointer());
		if (!preset_info.name.empty())
		{
			presets.add({ preset_info.name.c_str(), path.getFullPathName(), FxModel::PresetType::AppPreset });
		}
	}

	FileSearchPath user_preset_search_path(::ezs::userPresetsFolder().getFullPathName());
	auto user_preset_paths = user_preset_search_path.findChildFiles(File::findFiles, false, "*.fac");
	for (auto path : user_preset_paths)
	{
		auto preset_info = dfx_dsp_->getPresetInfo(path.getFullPathName().toWideCharPointer());
		if (!preset_info.name.empty())
		{
			presets.add({ preset_info.name.c_str(), path.getFullPathName(), FxModel::PresetType::UserPreset });
		}
	}

	// Mark presets that have an auto-saved version as modified
	const auto listed = [&presets](const String& name) {
		for (const auto& preset : presets)
			if (preset.name == name) return true;
		return false;
	};
	for (auto& preset : presets)
	{
		if (preset.type == FxModel::PresetType::AppPreset)
			EZPresets::moveOldAutoSave(File(getAutoSavePath()), preset.name, listed);
		if (File(getAutoSavePresetPath(preset.name)).existsAsFile())
			preset.modified = true;
	}

	FxModel::getModel().initPresets(presets);
}

void FxController::showView()
{
	if (view_ == ViewType::Pro)
	{
		if (main_window_ != nullptr) main_window_->showProView();
	}
	else
	{
		if (main_window_ != nullptr) main_window_->showLiteView();
	}
}

void FxController::switchView()
{
	if (view_ == ViewType::Pro)
	{
		view_ = ViewType::Lite;
		if (main_window_ != nullptr) main_window_->showLiteView();
		settings_.setInt("view", static_cast<int>(view_));
	}
	else
	{
		view_ = ViewType::Pro;
		if (main_window_ != nullptr) main_window_->showProView();
		settings_.setInt("view", static_cast<int>(view_));
	}
}

ViewType FxController::getCurrentView()
{
	return view_;
}

void FxController::hideMainWindow()
{
	if (main_window_ != nullptr && main_window_->isOnDesktop())
	{
		if (main_window_ != nullptr) main_window_->removeFromDesktop();
		if (main_window_ != nullptr) main_window_->setVisible(false);
		settings_.setBool("run_minimized", true);
	}

	if (minimize_tip_)
	{
		minimize_tip_ = false;
		Timer::callAfterDelay(2000, []() {
			FxModel::getModel().pushMessage(TRANS("FxSound in system tray\r\nClick FxSound icon to reopen"));
			});
	}
}

void FxController::showMainWindow()
{
	if (main_window_ != nullptr)
	{
		settings_.setBool("run_minimized", false);
		if (main_window_ != nullptr) main_window_->show();

		auto power = FxModel::getModel().getPowerState();
		if (main_window_ != nullptr) main_window_->setIcon(power, audio_process_on_);

		if (survey_tip_)
		{
			uint32_t survey_timer = settings_.getInt("survey_timer");
			if (survey_timer == 0)
			{
				survey_timer = std::time(nullptr) + (7 * (24 * 60 * 60));
				settings_.setInt("survey_timer", survey_timer);
			}
			else
			{
				uint32_t current_time = std::time(nullptr);
				if (current_time > survey_timer)
				{
					survey_tip_ = false;
					settings_.setBool("survey_displayed", true);
					String message = TRANS("Thanks for using FxSound! Would you be\r\ninterested in helping us by taking a quick 4 minute\r\nsurvey so we can make FxSound better?");
					if (authenticated_)
					{
						FxModel::getModel().pushMessage(message, { TRANS("Take the survey."), "https://forms.gle/ATx1ayXDWRaMdiR59" });
					}
				}
			}
		}
	}
}

bool FxController::isMainWindowVisible()
{
	if (main_window_ != nullptr)
	{
		return main_window_->isOnDesktop() && main_window_->isVisible();
	}

	return false;
}

void FxController::setMenuClicked(bool clicked)
{
	settings_.setBool("menu_clicked", clicked);
	FxModel::getModel().setMenuClicked(clicked);
}

FxWindow* FxController::getMainWindow()
{
	return main_window_;
}

Point<int> FxController::getSystemTrayWindowPosition(int width, int height)
{
	return system_tray_view_ != nullptr ? system_tray_view_->getSystemTrayWindowPosition(width, height) : Point<int>();
}

void FxController::autoSaveModifiedPreset()
{
	auto& model = FxModel::getModel();
	if (model.isPresetModified())
		autoSavePreset(model.getSelectedPreset());
}

bool FxController::exit()
{
	autoSaveModifiedPreset();

	ezRequestQuit();

	return true;
}

void FxController::setOwnRouteControls(bool enabled, bool power)
{
    ownRouteControls_ = enabled;
    FxModel::getModel().setPowerState(enabled && power);
}

void FxController::setPowerState(bool power_state)
{
    if (ownRouteControls_)
    {
        FxModel::getModel().setPowerState(power_state);
        return;
    }
	if (!hasEngine()) return;
	if (!dfx_enabled_ || SysInfo::isRemoteSession())
	{
		if (main_window_ != nullptr) main_window_->enablePowerButton(false);

		FxModel::getModel().setPowerState(false);
		powerOn(false);

		if (system_tray_view_ != nullptr) system_tray_view_->setStatus(false, false);
		if (main_window_ != nullptr) main_window_->setIcon(false, false);
		
		return;
    }
	
	if (main_window_ != nullptr) main_window_->enablePowerButton(true);

	if (power_state && output_error_.isNotEmpty())
	{
		FxModel::getModel().pushMessage(output_error_);
		power_state = false;
	}
	else
	{
		settings_.setBool("power", power_state);
	}

	FxModel::getModel().setPowerState(power_state);
	powerOn(power_state);

	if (system_tray_view_ != nullptr) system_tray_view_->setStatus(power_state, audio_process_on_);
	if (main_window_ != nullptr) main_window_->setIcon(power_state, audio_process_on_);
}

String FxController::resolvePresetName(const String& saved_name) const
{
	auto& model = FxModel::getModel();
	return EZPresets::resolve(saved_name, [&model](const String& name) {
		for (auto i = 0; i < model.getPresetCount(); i++)
			if (model.getPreset(i).name == name) return true;
		return false;
	});
}

bool FxController::setPreset(const String& preset_name, bool notify)
{
	auto& model = FxModel::getModel();
	const auto current_name = resolvePresetName(preset_name);

	auto preset_count = model.getPresetCount();
	for (auto i = 0; i < preset_count; i++)
	{
		if (model.getPreset(i).name == current_name)
		{
			return setPreset(i, notify);
		}
	}

	return false;
}

bool FxController::setPreset(int selected_index, bool notify)
{
	auto& model = FxModel::getModel();

	if (selected_index < 0 || selected_index >= model.getPresetCount())
	{
		return false;
	}

	auto preset = model.getPreset(selected_index);

	auto current_preset = model.getSelectedPreset();
	// Auto-save the current preset if it was modified before switching away
	if (selected_index != current_preset)
	{
		if (preset_dirty_ && model.isPresetModified(current_preset) && !autoSavePreset(current_preset))
		{
			model.pushMessage(TRANS("Could not save preset changes."));
			return false;
		}
	}

    float headroom = 0;
    String profileDescription;
    const auto profile = EZPresets::profileName(preset.name);
    const bool listeningProfile = profile.isNotEmpty() && EZPresets::get(profile, headroom, profileDescription);
    if (listeningProfile && getNumEqBands() != 31)
        setNumEqBands(31);

    if (preset.path.isNotEmpty())
	{
		// If this preset has an auto-saved version, load it instead of the original
		auto auto_save_path = getAutoSavePresetPath(preset.name);
        const bool modified = File(auto_save_path).existsAsFile();
        const auto loadPath = modified ? auto_save_path : preset.path;
        const auto loadResult = [&] {
            const auto lock = relayDspGate_.controlLockIfRelay();
            return dfx_dsp_->loadPreset(loadPath.toWideCharPointer());
        }();
        if (loadResult != 0) {
            return false;
        }
        model.setPresetModified(selected_index, modified);

		settings_.setString("preset", preset.name);
		model.selectPreset(selected_index, true);

		for (auto e = 0; e < FxEffects::EffectType::NumEffects; e++)
		{
			auto value = dfx_dsp_->getEffectValue(static_cast<DfxDsp::Effect>(e));
			dfx_dsp_->setEffectValue(static_cast<DfxDsp::Effect>(e), value * 10);
		}

		auto num_bands = getNumEqBands();
		for (auto b = 0; b < num_bands; b++)
		{
			const auto relayBandLock = relayDspGate_.controlLockIfRelay();
			dfx_dsp_->setEqBandFrequency(b, dfx_dsp_->getEqBandFrequency(b));
			dfx_dsp_->setEqBandBoostCut(b, dfx_dsp_->getEqBandBoostCut(b));
		}
	}

    if (listeningProfile) {
        setMasterGain(headroom);
        setVolumeLeveling(0.0f);
    }

	if (notify && FxModel::getModel().getPowerState())
	{
		model.pushMessage(TRANS("Preset: ") + model.getPreset(selected_index).name);
	}

	return true;
}

String FxController::setOutput(const String output_device_id, bool notify)
{
	if (audio_passthru_ == nullptr)
		return TRANS("Turn DSP power on first.");
	const auto devices = audio_passthru_->getSoundDevices(false);
	const std::wstring id(output_device_id.toWideCharPointer());
	ez::trace::line(L"gui setOutput id=%ls devices=%d notify=%d", id.c_str(), static_cast<int>(devices.size()), notify ? 1 : 0);
	const auto match = std::find_if(devices.begin(), devices.end(), [&](const SoundDevice& device) {
		return device.pwszID == id;
	});
	if (match == devices.end())
		return ez::endpoint::refusalText(id.c_str(), nullptr);

	const auto candidate = playbackCandidate(*match);
	if (const auto* reason = ez::endpoint::refusalText(id.c_str(), &candidate))
		return reason;

	const bool switched = audio_passthru_->setAsPlaybackDevice(*match);
	ez::trace::line(L"gui setOutput id=%ls setAsPlaybackDevice=%d", id.c_str(), switched ? 1 : 0);
	if (!switched)
		return TRANS("Could not switch to that playback output.");

	output_changed_ = true;
	updateOutputs(audio_passthru_->getSoundDevices(false));
	if (notify)
		FxModel::getModel().pushMessage(TRANS("Output: ") + output_device_name_);
	return {};
}

String FxController::setOutputRequest(const String& request, bool notify)
{
	if (audio_passthru_ == nullptr)
		return TRANS("Turn DSP power on first.");
	ez::trace::line(L"gui setOutputRequest request=%ls", request.toWideCharPointer());
	const auto devices = audio_passthru_->getSoundDevices(false);
	if (request.trim().isEmpty())
		return TRANS("Specify a playback endpoint ID or name.");

	const auto exact = std::find_if(devices.begin(), devices.end(), [&](const SoundDevice& device) {
		return request == device.pwszID.c_str();
	});
	if (exact != devices.end())
		return setOutput(request, notify);

	const SoundDevice* match = nullptr;
	for (const auto& device : devices)
	{
		if (!device.isActive || request != device.deviceFriendlyName.c_str())
			continue;
		if (match != nullptr)
			return TRANS("More than one output has that name. Use the endpoint ID.");
		match = &device;
	}
	if (match == nullptr)
		return TRANS("No active playback output matches.");
	return setOutput(match->pwszID.c_str(), notify);
}

void FxController::setOutput(int output, bool notify)
{
	auto output_devices = FxModel::getModel().getOutputDevices();
	ez::trace::line(L"gui setOutput(index) index=%d list=%d id=%ls", output, static_cast<int>(output_devices.size()),
		(output >= 0 && static_cast<size_t>(output) < output_devices.size()) ? output_devices[output].pwszID.c_str() : L"(out of range)");

	if (output >= 0 && static_cast<size_t>(output) < output_devices.size())
	{
		const auto error = setOutput(output_devices[output].pwszID.c_str(), notify);
		if (error.isNotEmpty())
		{
			FxModel::getModel().pushMessage(error);
			auto& model = FxModel::getModel();
			model.setSelectedOutput(model.getSelectedOutput());
		}
	}
}

bool FxController::isPlaybackDeviceAvailable()
{
	return playback_device_available_;
}

void FxController::checkDeviceChanges()
{
	if (audio_passthru_ != nullptr)
		updateOutputs(audio_passthru_->getSoundDevices(false));
}

void FxController::savePreset(const String& preset_name)
{
	ScopedLock lock(save_lock_);

	auto& model = FxModel::getModel();

	auto preset_index = model.getSelectedPreset();
	auto preset = model.getPreset(preset_index);

	if (preset_name.isEmpty())
	{
		const auto folder = ::ezs::userPresetsFolder();
		if (!folder.createDirectory() || dfx_dsp_->savePreset(
			preset.name.toWideCharPointer(), folder.getFullPathName().toWideCharPointer()) != 0)
		{
			model.pushMessage(TRANS("Could not save preset changes."));
			return;
		}

		deleteAutoSavedPreset(preset.name);
		model.setPresetModified(preset_index, false);

		model.pushMessage(FormatString(TRANS(L"Changes to preset %s are saved."), preset.name));
	}
	else
	{
		const auto folder = ::ezs::userPresetsFolder();
		if (!folder.createDirectory() || dfx_dsp_->savePreset(
			preset_name.toWideCharPointer(), folder.getFullPathName().toWideCharPointer()) != 0)
		{
			model.pushMessage(TRANS("Could not save preset changes."));
			return;
		}

		deleteAutoSavedPreset(preset.name);

		initPresets();

		setPreset(preset_name);

		model.pushMessage(FormatString(TRANS("New preset %s is saved."), preset_name));

		if (model.getUserPresetCount() == FxController::getInstance().getMaxUserPresets())
		{
			Thread::sleep(2000);
			model.pushMessage(TRANS("Reached the limit on new presets."));
		}
	}
}

void FxController::renamePreset(const String& new_name)
{
	ScopedLock lock(save_lock_);

	auto& model = FxModel::getModel();

	auto preset_index = model.getSelectedPreset();
	auto preset = model.getPreset(preset_index);

	if (preset.name == new_name) return;
	if (preset.type == FxModel::PresetType::UserPreset)
	{
		const auto folder = ::ezs::userPresetsFolder();
		if (!folder.createDirectory() || dfx_dsp_->savePreset(
			new_name.toWideCharPointer(), folder.getFullPathName().toWideCharPointer()) != 0)
		{
			model.pushMessage(TRANS("Could not save preset changes."));
			return;
		}

		wchar_t old_path[MAX_PATH] = {};
		wcscpy_s(old_path, preset.path.toWideCharPointer());
		if (preset.path.length() + 1 < MAX_PATH)
		{
			old_path[preset.path.length() + 1] = L'\0';
		}
		SHFILEOPSTRUCT file_op = { NULL, FO_DELETE, old_path, L"",
								   FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT, FALSE, 0, L"" };
		SHFileOperation(&file_op);

		initPresets();

		setPreset(new_name);

		deleteAutoSavedPreset(preset.name);
		model.setPresetModified(FxModel::getModel().getSelectedPreset(), false);
	}
}

void FxController::deletePreset()
{
	auto& model = FxModel::getModel();

	auto preset_index = model.getSelectedPreset();
	auto preset = model.getPreset(preset_index);

	if (preset.type == FxModel::PresetType::UserPreset)
	{
		deleteAutoSavedPreset(preset.name);

		wchar_t path[MAX_PATH] = {};

		wcscpy_s(path, preset.path.toWideCharPointer());
		if (preset.path.length() + 1 < MAX_PATH)
		{
			path[preset.path.length() + 1] = L'\0';
		}

		SHFILEOPSTRUCT file_op = { NULL, FO_DELETE, path, L"",
								   FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT, FALSE, 0, L"" };
		SHFileOperation(&file_op);

		initPresets();

		auto device_config = DeviceConfig::getDeviceConfig(settings_, getOutputName());
		if (device_config.preset.isNotEmpty())
		{
			setPreset(device_config.preset, false);
		}
		else
		{
			setPreset(0);
		}

		FxModel::getModel().pushMessage(FormatString(TRANS("Preset %s is deleted."), preset.name));
	}
}

void FxController::undoPreset()
{
	auto& model = FxModel::getModel();

	auto preset_index = model.getSelectedPreset();
	if (!model.isPresetModified(preset_index))
		return;

	model.setPresetModified(preset_index, false);

	// Delete auto-save and clear modified flag before calling setPreset so it loads from original path
	auto preset = model.getPreset(preset_index);
	deleteAutoSavedPreset(preset.name);

	setPreset(preset_index);
}

void FxController::resetPresets()
{
	auto& model = FxModel::getModel();

	setNumEqBands(DEFAULT_NUM_EQ_BANDS);
	setVolumeLeveling(DEFAULT_VOLUME_LEVELING);
	setBalance(DEFAULT_BALANCE);
	setFilterQ(DEFAULT_FILTER_Q);
	setMasterGain(DEFAULT_MASTER_GAIN);

	auto count = model.getPresetCount();
	for (auto i = 0; i < count; i++)
	{
		auto preset = model.getPreset(i);
		if (preset.modified)
		{
			deleteAutoSavedPreset(preset.name);
		}

		if (preset.type == FxModel::PresetType::UserPreset)
		{
			wchar_t path[MAX_PATH] = {};

			wcscpy_s(path, preset.path.toWideCharPointer());
			if (preset.path.length() + 1 < MAX_PATH)
			{
				path[preset.path.length() + 1] = L'\0';
			}

			SHFILEOPSTRUCT file_op = { NULL, FO_DELETE, path, L"",
									   FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT, FALSE, 0, L"" };
			SHFileOperation(&file_op);
		}
	}

	initPresets();

	auto device_config = DeviceConfig::getDeviceConfig(settings_, getOutputName());
	if (device_config.preset.isNotEmpty())
	{
		setPreset(device_config.preset, false);
	}
	else
	{
		setPreset(0);
	}

	FxModel::getModel().pushMessage(TRANS("Presets are restored to factory defaults"));
}

bool FxController::exportPresets(const Array< FxModel::Preset>& presets)
{
	auto path_name = File::addTrailingSeparator(File::getSpecialLocation(File::SpecialLocationType::userDocumentsDirectory).getFullPathName()) + L"EZ Sound\\Presets\\Export\\";

	File path(path_name);
	if (!path.exists())
	{
		path.createDirectory();
	}

	bool exported = false;

	for (auto preset : presets)
	{
		bool skip = false;

		auto preset_file = File(path_name + preset.name + ".fac");
		if (preset_file.exists())
		{
			if (!FxConfirmationMessage::showMessage(FormatString(TRANS("Preset file %s already exists in the export path, do you want to overwrite the preset file?"), preset.name)))
			{
				skip = true;
			}
		}

		if (!skip)
		{
			dfx_dsp_->exportPreset(preset.path.toWideCharPointer(), preset.name.toWideCharPointer(), path.getFullPathName().toWideCharPointer());
			exported = true;
		}
	}

	return exported;
}

bool FxController::importPresets(const Array<File>& preset_files, StringArray& imported_presets, StringArray& skipped_presets)
{
	File path = ::ezs::userPresetsFolder();
	auto path_name = path.getFullPathName();
	if (!path.exists())
	{
		path.createDirectory();
	}

	auto& model = FxModel::getModel();

	for (auto preset_file : preset_files)
	{
		auto preset_info = dfx_dsp_->getPresetInfo(preset_file.getFullPathName().toWideCharPointer());
		if (model.isPresetNameValid(preset_info.name.c_str()))
		{
			File import_file(path_name + "\\" + preset_info.name.c_str() + ".fac");
			if (preset_file.copyFileTo(import_file))
			{
				imported_presets.add(preset_info.name.c_str());
			}
		}
		else
		{
			skipped_presets.add(preset_info.name.c_str());
		}
	}

	if (!imported_presets.isEmpty())
	{
		initPresets();

		auto preset_name = settings_.getString("preset");
		setPreset(preset_name);

		return true;
	}

	return false;
}

void FxController::initOutputs(std::vector<SoundDevice>& sound_devices)
{
	auto device_configs_version = settings_.getInt("device_configs_version");
	if (device_configs_version != 2)
	{
		DeviceConfig::initDeviceConfigs(settings_, sound_devices);
		settings_.setInt("device_configs_version", 2);
	}
	else
	{
		auto device_configs = DeviceConfig::loadDeviceConfigs(settings_, "device_configs");
		if (device_configs.size() == 0)
		{
			// First time running the app, initialize device configs with sound devices
			DeviceConfig::initDeviceConfigs(settings_, sound_devices);
			settings_.setInt("device_configs_version", 2);
		}
		else
		{
			// Update device configs when relaunching the app
			DeviceConfig::updateDeviceConfigs(settings_, sound_devices);
		}
	}


	updateOutputs(sound_devices);
}

void FxController::updateOutputs(const std::vector<SoundDevice>& sound_devices)
{
	auto& model = FxModel::getModel();
	const auto previous = model.getSelectedOutput();
	const auto saved_id = ez::route::readStored(L"user_selected_playback");
	const auto previous_error = output_error_;
	std::vector<ez::endpoint::Candidate> candidates;
	std::vector<SoundDevice> available_outputs;
	const ez::endpoint::Candidate* saved_candidate = nullptr;
	candidates.reserve(sound_devices.size());
	dfx_enabled_ = false;

	for (const auto& device : sound_devices)
	{
		candidates.push_back(playbackCandidate(device));
		if (device.pwszID == saved_id)
			saved_candidate = &candidates.back();
		if (ez::endpoint::usable(candidates.back()))
			available_outputs.push_back(device);
		if (device.isDFXDevice)
			dfx_enabled_ = true;
	}
	const auto choice = ez::endpoint::choose(candidates.data(), static_cast<int>(candidates.size()),
		saved_id.c_str(), nullptr, nullptr);
	ez::trace::line(L"gui updateOutputs saved=%ls candidates=%d choice.index=%d chosen=%ls power=%d", saved_id.c_str(),
		static_cast<int>(candidates.size()), choice.index,
		choice.index >= 0 ? sound_devices[choice.index].pwszID.c_str() : L"(none)", model.getPowerState() ? 1 : 0);
	// Device priorities only order choices in the picker.
	sortByDeviceConfigPriority(available_outputs);
	const auto same_row = [](const SoundDevice& left, const SoundDevice& right) {
		return left.pwszID == right.pwszID && left.deviceFriendlyName == right.deviceFriendlyName
			&& left.deviceNumChannel == right.deviceNumChannel;
	};
	const bool list_changed = !std::equal(available_outputs.begin(), available_outputs.end(),
		active_output_devices_.begin(), active_output_devices_.end(), same_row);
	if (list_changed)
	{
		active_output_devices_ = std::move(available_outputs);
		model.initOutputs(active_output_devices_);
	}

	if (choice.index < 0)
	{
		output_error_ = ez::endpoint::refusalText(saved_id.c_str(), saved_candidate);
		output_device_name_.clear();
		if (audio_passthru_ != nullptr) audio_passthru_->mute(true);
		if (!previous.pwszID.empty() || list_changed)
			model.setSelectedOutput({});
		if (model.getPowerState())
		{
			model.setPowerState(false);
			powerOn(false);
			if (system_tray_view_ != nullptr) system_tray_view_->setStatus(false, false);
			if (main_window_ != nullptr) main_window_->setIcon(false, false);
		}
		if (previous_error != output_error_)
			model.pushMessage(output_error_);
		return;
	}

	const auto& selected = sound_devices[choice.index];
	output_error_.clear();
	output_device_name_ = selected.deviceFriendlyName.c_str();
	if (list_changed || !same_row(previous, selected))
		model.setSelectedOutput(selected);
	if (previous.pwszID != selected.pwszID)
	{
		const auto config = DeviceConfig::getDeviceConfig(settings_, output_device_name_);
		if (config.preset.isNotEmpty())
			setPreset(config.preset, false);
	}
	if (audio_passthru_ != nullptr) audio_passthru_->mute(false);
}

void FxController::sortByDeviceConfigPriority(std::vector<SoundDevice>& devices)
{
	auto device_configs = DeviceConfig::loadDeviceConfigs(settings_, "device_configs");

	std::stable_sort(devices.begin(), devices.end(),
		[&](const SoundDevice& a, const SoundDevice& b) {
			return compareOutputDevicePriority(
				String(a.deviceFriendlyName.c_str()),
				String(b.deviceFriendlyName.c_str()),
				device_configs) < 0;
		});
}

void FxController::powerOn(bool on)
{
	ez::trace::line(L"gui powerOn on=%d dfx_enabled=%d", on ? 1 : 0, dfx_enabled_ ? 1 : 0);
    dfx_dsp_->powerOn(on);
    // Keep existing app sessions on the same endpoint during a live bypass.
    // On exit, the audio bridge restores the physical Windows output.
    if (dfx_enabled_ && !SysInfo::isRemoteSession())
    {
        if (!isTimerRunning()) startTimer(100);
    }
    else
    {
        stopTimer();
        if (audio_passthru_ != nullptr) audio_passthru_->restoreDefaultPlaybackDevice();
    }
}

float FxController::getEffectValue(FxEffects::EffectType effect)
{
	return dfx_dsp_->getEffectValue(static_cast<DfxDsp::Effect>(effect));
}

void FxController::setEffectValue(FxEffects::EffectType effect, float value)
{
	if (value < 0 || value > 10)
	{
		return;
    }

	dfx_dsp_->setEffectValue(static_cast<DfxDsp::Effect>(effect), value);

	auto& model = FxModel::getModel();
	if (!model.isPresetModified())
	{
		model.setPresetModified(model.getSelectedPreset(), true);
	}
	preset_dirty_ = true;
}

int FxController::getNumEqBands()
{
	return dfx_dsp_->getNumEqBands();
}

void FxController::setNumEqBands(int num_bands)
{
	{
		const auto lock = relayDspGate_.controlLockIfRelay();
		dfx_dsp_->setNumBands(num_bands);
	}
	settings_.setInt("num_bands", num_bands);
}

float FxController::getVolumeLeveling()
{
	return dfx_dsp_->getVolumeLeveling();
}

void FxController::setVolumeLeveling(float gain_db)
{
	gain_db = std::round(gain_db * 2.0f) / 2.0f;
	dfx_dsp_->setVolumeLeveling(gain_db);
	settings_.setDouble("volume_leveling", gain_db);
}

float FxController::getBalance()
{
	return dfx_dsp_->getBalance();
}

void FxController::setBalance(float balance_db)
{
	balance_db = std::round(balance_db);
	dfx_dsp_->setBalance(balance_db);
	settings_.setDouble("balance", balance_db);
}

float FxController::getMasterGain()
{
	return dfx_dsp_->getMasterGain();
}

void FxController::setMasterGain(float gain_db)
{
	gain_db = std::round(gain_db);
	dfx_dsp_->setMasterGain(gain_db);
	settings_.setDouble("master_gain", gain_db);
}

float FxController::getFilterQ()
{
	return dfx_dsp_->getFilterQ();
}

void FxController::setFilterQ(float q_multiplier)
{
	q_multiplier = std::round(q_multiplier * 2.0f) / 2.0f;
	dfx_dsp_->setFilterQ(q_multiplier);
	settings_.setDouble("filter_q", q_multiplier);
}

bool FxController::isAudioProcessing()
{
	return audio_process_on_;
}

float FxController::getEqBandFrequency(int band_num)
{
	if (band_num < getNumEqBands())
	{
		return dfx_dsp_->getEqBandFrequency(band_num);
	}
	else
	{
		return 0;
	}
}

void FxController::setEqBandFrequency(int band_num, float freq)
{
	if (band_num < getNumEqBands())
	{
        float min_freq, max_freq;
        getEqBandFrequencyRange(band_num, &min_freq, &max_freq);
		if (freq < min_freq || freq > max_freq)
		{
			return;
        }

        {
            const auto lock = relayDspGate_.controlLockIfRelay();
            dfx_dsp_->setEqBandFrequency(band_num, freq);
        }

		auto& model = FxModel::getModel();
		if (!model.isPresetModified())
		{
			model.setPresetModified(model.getSelectedPreset(), true);
		}
		preset_dirty_ = true;
	}
}

void FxController::getEqBandFrequencyRange(int band_num, float* min_freq, float* max_freq)
{
	if (band_num < getNumEqBands())
	{
		dfx_dsp_->getEqBandFrequencyRange(band_num, min_freq, max_freq);
	}
	else
	{
		*min_freq = 0;
		*max_freq = 0;
	}
}

float FxController::getEqBandBoostCut(int band_num)
{
	if (band_num < getNumEqBands())
	{
		return dfx_dsp_->getEqBandBoostCut(band_num);
	}
	else
	{
		return 0;
	}
}

void FxController::setEqBandBoostCut(int band_num, float boost)
{
	if (band_num < getNumEqBands())
	{
		if (boost < MIN_GAIN || boost > MAX_GAIN)
		{
			return;
        }

		{
			const auto lock = relayDspGate_.controlLockIfRelay();
			dfx_dsp_->setEqBandBoostCut(band_num, boost);
		}

		auto& model = FxModel::getModel();
		if (!model.isPresetModified())
		{
			model.setPresetModified(model.getSelectedPreset(), true);
		}
		preset_dirty_ = true;
	}
}

LRESULT CALLBACK FxController::eventCallback(HWND hwnd, const UINT message, const WPARAM w_param, const LPARAM l_param)
{
	static auto os = SystemStats::getOperatingSystemType();
	FxController* controller = (FxController*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

	switch (message)
	{
	case WM_POWERBROADCAST:
	{
		if (w_param == PBT_APMSUSPEND)
		{
			controller->onSystemSuspend();
		}
		else if (w_param == PBT_APMRESUMESUSPEND || w_param == PBT_APMRESUMEAUTOMATIC)
		{
			controller->onSystemResume();
		}
	}
	break;

	case WM_WTSSESSION_CHANGE:
	{
		WPARAM login_event = (os == SystemStats::OperatingSystemType::Windows7) ? WTS_CONSOLE_CONNECT : WTS_SESSION_DESKTOP_READY;

		if (w_param == login_event || w_param == WTS_SESSION_UNLOCK)
		{
			controller->setPowerState(controller->settings_.getBool("power"));
		}
		else if (w_param == WTS_CONSOLE_DISCONNECT)
		{
			controller->powerOn(false);
		}
		else if (w_param == WTS_REMOTE_CONNECT)
		{
			controller->setPowerState(controller->settings_.getBool("power"));
		}
	}
	}

	return DefWindowProc(hwnd, message, w_param, l_param);
}

void FxController::timerCallback()
{
	if (output_devices_changed_.exchange(false) && FxModel::getModel().getSelectedOutput().pwszID.empty())
		onSoundDeviceChange(true);

	if (output_changed_)
	{
		output_changed_ = false;
		Thread::sleep(200);
		return;
	}

	if (!FxModel::getModel().getSelectedOutput().pwszID.empty())
		if (audio_passthru_ != nullptr) audio_passthru_->processTimer();
	auto total_audio_process_time = dfx_dsp_->getTotalAudioProcessedTime();
	if (audio_process_time_ != total_audio_process_time)
	{
		audio_process_time_ = total_audio_process_time;
		audio_process_on_counter_++;
		audio_process_off_counter_ = 0;
	}
	else
	{
		audio_process_off_counter_++;
		audio_process_on_counter_ = 0;
	}

	auto power = FxModel::getModel().getPowerState();
	if (audio_process_on_counter_ == 5 && !audio_process_on_)
	{
		audio_process_on_ = true;
		if (system_tray_view_ != nullptr) system_tray_view_->setStatus(power, true);
		if (main_window_ != nullptr) main_window_->setIcon(power, true);
		if (main_window_ != nullptr) main_window_->startLogoAnimation();
		if (view_ == ViewType::Pro)
		{
			if (main_window_ != nullptr) main_window_->showProView();
			if (main_window_ != nullptr) main_window_->startVisualizer();
		}
	}
	if (audio_process_off_counter_ == 5 && audio_process_on_)
	{
		audio_process_on_ = false;
		if (system_tray_view_ != nullptr) system_tray_view_->setStatus(power, false);
		if (main_window_ != nullptr) main_window_->setIcon(power, false);
		if (main_window_ != nullptr) main_window_->stopLogoAnimation();
		if (view_ == ViewType::Pro)
		{
			if (main_window_ != nullptr) main_window_->showProView();
			if (main_window_ != nullptr) main_window_->pauseVisualizer();
		}
	}

	// Auto-save modified preset once per minute if there are unsaved changes
	static constexpr int AUTO_SAVE_INTERVAL = 600; // 600 ticks * 100ms = 60 seconds
	if (++auto_save_counter_ >= AUTO_SAVE_INTERVAL)
	{
		if (preset_dirty_)
		{
			autoSavePreset(FxModel::getModel().getSelectedPreset());
		}
		auto_save_counter_ = 0;
	}

	auto current_time = Time::getCurrentTime();
	if (auto_updates_ && current_time.getHours() == 10 && current_time.getMinutes() == 00 && current_time.getSeconds() == 0)
	{
		checkUpdates();
	}
}

void FxController::onSoundDeviceChange(bool processing)
{
	if (audio_passthru_ == nullptr)
		return; // EZS-002: engine detached
	if (session_id_ != WTSGetActiveConsoleSessionId())
		return; // Ignore device changes on another user session

	if (!processing)
	{
		// Core Audio notifications can arrive off the JUCE message thread.
		output_devices_changed_ = true;
		return;
	}

	ScopedLock auto_lock(lock_);
	output_devices_ = audio_passthru_->getSoundDevices(false);
	DeviceConfig::updateDeviceConfigs(settings_, output_devices_);
	updateOutputs(output_devices_);

	const auto available = audio_passthru_->isPlaybackDeviceAvailable();
	if (available != playback_device_available_ || (!available && output_error_.isEmpty()))
	{
		playback_device_available_ = available;
		if (FxModel::getModel().getSelectedOutputIndex() >= 0)
		{
			if (!available)
			{
				output_error_ = TRANS("EZ Sound could not open the selected playback output.");
				auto& model = FxModel::getModel();
				model.setPowerState(false);
				powerOn(false);
				if (system_tray_view_ != nullptr) system_tray_view_->setStatus(false, false);
				if (main_window_ != nullptr) main_window_->setIcon(false, false);
				model.pushMessage(output_error_);
			}
			FxModel::getModel().notifyOutputError();
		}
	}
}

void FxController::onSystemSuspend()
{
	if (FxModel::getModel().getPowerState())
	{
		if (audio_passthru_ != nullptr) audio_passthru_->mute(true);
	}
}

void FxController::onSystemResume()
{
	if (FxModel::getModel().getPowerState())
	{
		if (audio_passthru_ != nullptr) audio_passthru_->mute(false);
	}
}


// B12: every global shortcut for the five DSP actions ends here. The shortcut layer (EZHotkeySettings.h) owns
// registration, game-focus pause and settings. Each action keeps the power, session, preset and output guards it always had.
void FxController::runDspShortcut(DspShortcut action)
{
	if (action == DspShortcut::onOff)
	{
		if (!SysInfo::isRemoteSession())
		{
			auto power_state = !FxModel::getModel().getPowerState();
			setPowerState(power_state);

			String param = FxModel::getModel().getPowerState() ? TRANS(L"on") : TRANS(L"off");
			FxModel::getModel().pushMessage(FormatString(TRANS("FxSound is %s."), param));
		}
	}
	if (action == DspShortcut::openClose)
	{
		if (main_window_ != nullptr && main_window_->isOnDesktop())
		{
			hideMainWindow();
		}
		else
		{
			showMainWindow();
		}
	}
	if (action == DspShortcut::nextPreset && FxModel::getModel().getPowerState())
	{
		auto preset_index = FxModel::getModel().getSelectedPreset();
		auto preset_count = FxModel::getModel().getPresetCount();
		if (preset_count > 1)
		{
			if (preset_index < preset_count - 1)
			{
				preset_index++;
			}
			else
			{
				preset_index = 0;
			}

			setPreset(preset_index);
		}
	}
	if (action == DspShortcut::previousPreset && FxModel::getModel().getPowerState())
	{
		auto preset_index = FxModel::getModel().getSelectedPreset();
		auto preset_count = FxModel::getModel().getPresetCount();
		if (preset_count > 1)
		{
			if (preset_index != 0)
			{
				preset_index--;
			}
			else
			{
				preset_index = preset_count - 1;
			}

			setPreset(preset_index);
		}
	}
	if (action == DspShortcut::nextOutput)
	{
		auto output_index = 0;
		for (auto& output_device : active_output_devices_)
		{
			if (FxModel::getModel().getSelectedOutput().pwszID == output_device.pwszID)
			{
				break;
			}
			output_index++;
		}
		int count = 0;
		while (count < active_output_devices_.size())
		{
			count++;
			if (output_index < active_output_devices_.size() - 1)
			{
				output_index++;
			}
			else
			{
				output_index = 0;
			}

			if (active_output_devices_[output_index].deviceNumChannel >= 2)
			{
				setOutput(output_index);
				break;
			}
		}
	}
}

// One-time import of the old FxSound packed hotkeys (mod << 16 | vk). Unset keys carry the old defaults. Zero is an explicit clear.
std::map<std::string, int> FxController::legacyPackedHotkeys()
{
	struct Legacy { const char* id; const char* key; int fallback; };
	constexpr int ctrlShift = (MOD_CONTROL | MOD_SHIFT) << 16;
	const Legacy legacy[] = {
		{ "dsp:onoff", HK_CMD_ON_OFF, ctrlShift | 'Q' },
		{ "dsp:openclose", HK_CMD_OPEN_CLOSE, ctrlShift | 'E' },
		{ "dsp:nextpreset", HK_CMD_NEXT_PRESET, ctrlShift | 'A' },
		{ "dsp:previouspreset", HK_CMD_PREVIOUS_PRESET, ctrlShift | 'Z' },
		{ "dsp:nextoutput", HK_CMD_NEXT_OUTPUT, ctrlShift | 'W' },
	};
	std::map<std::string, int> packed;
	for (const auto& item : legacy)
	{
		const int stored = settings_.getInt(item.key, -1);
		packed[item.id] = stored < 0 ? item.fallback : stored;
	}
	return packed;
}

// The user's old On/Off choice only. Whether this PC can run shortcuts at all is legacyHotkeysSupported().
bool FxController::legacyHotkeysEnabled()
{
	return settings_.getBool("hotkeys", true);
}

bool FxController::legacyHotkeysSupported()
{
	return SysInfo::canSupportHotkeys();
}

bool FxController::isHelpTooltipsHidden()
{
	return hide_help_tooltips_;
}

void FxController::setHelpTooltipsHidden(bool status)
{
	hide_help_tooltips_ = status;
	settings_.setBool("hide_help_tooltips", status);
	if (main_window_ != nullptr) main_window_->repaint();
}

bool FxController::isNotificationsHidden()
{
	return hide_notifications_;
}

void FxController::setNotificationsHidden(bool status)
{
	hide_notifications_ = status;
	settings_.setBool("hide_notifications", status);
}

String FxController::getLanguage() const
{
	return language_;
}

void FxController::setLanguage(String language_code)
{
	if (language_code.isEmpty())
	{
		language_code = "en";
	}

	language_ = language_code;
	settings_.setString("language", language_);

	LocalisedStrings::setCurrentMappings(nullptr);

	if (language_.startsWithIgnoreCase("ko"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ko_txt, BinaryData::FxSound_ko_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("vi"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_vi_txt, BinaryData::FxSound_vi_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("id"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_id_txt, BinaryData::FxSound_id_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("pt-br"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ptbr_txt, BinaryData::FxSound_ptbr_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("pt"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_pt_txt, BinaryData::FxSound_pt_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("es"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_es_txt, BinaryData::FxSound_es_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("zh-CN"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_zhCN_txt, BinaryData::FxSound_zhCN_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("zh-TW"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_zhTW_txt, BinaryData::FxSound_zhTW_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("fr"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_fr_txt, BinaryData::FxSound_fr_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("sv"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_sv_txt, BinaryData::FxSound_sv_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("it"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_it_txt, BinaryData::FxSound_it_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("ru"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ru_txt, BinaryData::FxSound_ru_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("ro"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ro_txt, BinaryData::FxSound_ro_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("tr"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_tr_txt, BinaryData::FxSound_tr_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("pl"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_pl_txt, BinaryData::FxSound_pl_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("de"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_de_txt, BinaryData::FxSound_de_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("hu"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::fxsound_hu_txt, BinaryData::fxsound_hu_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("th"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_th_txt, BinaryData::FxSound_th_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("nl"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_nl_txt, BinaryData::FxSound_nl_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("ja"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ja_txt, BinaryData::FxSound_ja_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("ar"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ar_txt, BinaryData::FxSound_ar_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("hr"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_hr_txt, BinaryData::FxSound_hr_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("ba"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ba_txt, BinaryData::FxSound_ba_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("fa"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_fa_txt, BinaryData::FxSound_fa_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("ua"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_ua_txt, BinaryData::FxSound_ua_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("no"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_no_txt, BinaryData::FxSound_no_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("sl"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_sl_txt, BinaryData::FxSound_sl_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("fi"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_fi_txt, BinaryData::FxSound_fi_txtSize), false));
	}
	else if (language_.startsWithIgnoreCase("cs"))
	{
		LocalisedStrings::setCurrentMappings(new LocalisedStrings(String::createStringFromData(BinaryData::FxSound_cs_txt, BinaryData::FxSound_cs_txtSize), false));
	}

	auto* theme = dynamic_cast<FxTheme*>(&LookAndFeel::getDefaultLookAndFeel());
	if (theme != nullptr)
	{
		theme->loadFont(language_);
	}

	if (main_window_ != nullptr)
	{
		if (main_window_ != nullptr) main_window_->sendLookAndFeelChange();
	}
}

String FxController::getLanguageName(String language_code) const
{
	if (language_code.startsWithIgnoreCase("en"))
	{
		return "English";
	}
	else if (language_code.startsWithIgnoreCase("ko"))
	{
		return L"\ud55c\uad6d\uc5b4";
	}
	else if (language_code.startsWithIgnoreCase("vi"))
	{
		return L"Ti\u1ebfng Vi\u1ec7t";
	}
	else if (language_code.startsWithIgnoreCase("id"))
	{
		return L"bahasa Indonesia";
	}
	else if (language_code.startsWithIgnoreCase("pt-br"))
	{
		return L"portugu\u00eas brasileiro";
	}
	else if (language_code.startsWithIgnoreCase("pt"))
	{
		return L"Portugu\u00eas";
	}
	else if (language_code.startsWithIgnoreCase("es"))
	{
		return L"Espa\u00f1ol";
	}
	else if (language_code.startsWithIgnoreCase("zh-CN"))
	{
		return L"\u7b80\u4f53\u4e2d\u6587";
	}
	else if (language_code.startsWithIgnoreCase("zh-TW"))
	{
		return L"\u7e41\u9ad4\u4e2d\u6587";
	}
	else if (language_code.startsWithIgnoreCase("sv"))
	{
		return L"svenska";
	}
	else if (language_code.startsWithIgnoreCase("fr"))
	{
		return L"fran\u00e7ais";
	}
	else if (language_code.startsWithIgnoreCase("it"))
	{
		return L"Italiano";
	}
	else if (language_code.startsWithIgnoreCase("ru"))
	{
		return L"\u0440\u0443\u0441\u0441\u043a\u0438\u0439";
	}
	else if (language_code.startsWithIgnoreCase("ro"))
	{
		return L"Rom\u00e2n\u0103";
	}
	else if (language_code.startsWithIgnoreCase("tr")) {
		return L"T\u00fcrk";
	}
	else if (language_code.startsWithIgnoreCase("pl"))
	{
		return L"Polski";
	}
	else if (language_code.startsWithIgnoreCase("de"))
	{
		return L"Deutsch";
	}
	else if (language_code.startsWithIgnoreCase("hu"))
	{
		return L"Magyar";
	}
	else if (language_code.startsWithIgnoreCase("th"))
	{
		return L"\u0e41\u0e1a\u0e1a\u0e44\u0e17\u0e22";
	}
	else if (language_code.startsWithIgnoreCase("nl"))
	{
		return L"Nederlands";
	}
	else if (language_code.startsWithIgnoreCase("ja"))
	{
		return L"\u65e5\u672c\u8a9e";
	}
	else if (language_code.startsWithIgnoreCase("ar"))
	{
		return L"\u0627\u0644\u0639\u0631\u0628\u064a\u0629";
	}
	else if (language_code.startsWithIgnoreCase("hr"))
	{
		return L"hrvatski";
	}
	else if (language_code.startsWithIgnoreCase("ba"))
	{
		return L"bosanski";
	}
	else if (language_code.startsWithIgnoreCase("fa"))
	{
		return L"\u0641\u0627\u0631\u0633\u06cc";
	}
	else if (language_code.startsWithIgnoreCase("ua"))
	{
		return L"\u0443\u043a\u0440\u0430\u0457\u043d\u0441\u044c\u043a\u0430";
	}
	else if (language_code.startsWithIgnoreCase("no"))
	{
		return L"Norsk";
	}
	else if (language_code.startsWithIgnoreCase("sl"))
	{
		return L"Sloven\u0161\u010dina";
	}
	else if (language_code.startsWithIgnoreCase("fi"))
	{
		return L"Suomi";
	}
	else if (language_code.startsWithIgnoreCase("cs"))
	{
		return L"\u010cesky";
    }

	return "English";
}

int FxController::getMaxUserPresets() const
{
	return max_user_presets_;
}

bool FxController::getAutoUpdates()
{
	return auto_updates_;
}

void FxController::setAutoUpdates(bool enable)
{
	auto_updates_ = enable;
	settings_.setBool("automatic_updates", enable);
}

void FxController::checkUpdates()
{
    return; // Custom builds never invoke the upstream updater.
}

void FxController::saveWindowPosition(int x, int y)
{
	settings_.setInt("window_x", x);
	settings_.setInt("window_y", y);
}

void FxController::getWindowPosition(int& x, int& y)
{
	x = settings_.getInt("window_x", 0);
	y = settings_.getInt("window_y", 0);
}

juce::Array<DeviceConfig> FxController::getDeviceConfigs()
{
	auto device_configs = DeviceConfig::loadDeviceConfigs(settings_, "device_configs");
	for (auto& config : device_configs)
		config.preset = resolvePresetName(config.preset);
	return device_configs;
}

void FxController::saveDeviceConfigs(const juce::Array<DeviceConfig>& device_configs)
{
	DeviceConfig::saveDeviceConfigs(settings_, "device_configs", device_configs);
}

bool FxController::isOutputDeviceConnected(const String& output_device_name)
{
	for (auto& output_device : active_output_devices_)
	{
		if (output_device_name == output_device.deviceFriendlyName.c_str())
		{
			return true;
		}
	}

	return false;
}

bool FxController::isOutputDevicePresent(const String& output_device_name)
{
	for (auto& output_device : output_devices_)
	{
		if (output_device.isRealDevice && output_device_name == output_device.deviceFriendlyName.c_str())
		{
			return true;
		}
	}

	return false;
}

int FxController::compareOutputDevicePriority(const String& output_device_name1, const String& output_device_name2, const juce::Array<DeviceConfig>& device_configs)
{
	int priority1 = (int)device_configs.size();
	int priority2 = (int)device_configs.size();
	int index = 0;

	for (auto& device_config : device_configs)
	{
		if (device_config.device_name == output_device_name1)
			priority1 = index;
		if (device_config.device_name == output_device_name2)
			priority2 = index;

		if (priority1 != (int)device_configs.size() && priority2 != (int)device_configs.size())
			break;

		index++;
	}

	return priority1 - priority2;
}

void FxController::refreshOutputList()
{
	sortByDeviceConfigPriority(active_output_devices_);
	FxModel::getModel().initOutputs(active_output_devices_);
	FxModel::getModel().setSelectedOutput(FxModel::getModel().getSelectedOutput());
}

const String& FxController::getOutputName()
{
	return output_device_name_;
}

bool FxController::isNewOutputPrioritized()
{
	return settings_.getBool("prioritize_new_output", false);
}

void FxController::setNewOutputPrioritized(bool prioritize)
{
	settings_.setBool("prioritize_new_output", prioritize);
}

FxThemeMode FxController::getThemeMode()
{
	return FxTheme::getThemeMode();
}

void FxController::setThemeMode(FxThemeMode mode)
{
	if (mode == getThemeMode())
	{
		return;
	}

	FxTheme::setThemeMode(mode);
	settings_.setInt("theme_mode", static_cast<int>(mode));
	setLanguage(getLanguage()); // To reload font for the new theme
	if (main_window_ != nullptr) main_window_->sendLookAndFeelChange();

	auto power = FxModel::getModel().getPowerState();
	if (main_window_ != nullptr) main_window_->setIcon(power, audio_process_on_);
	if (system_tray_view_ != nullptr) system_tray_view_->setStatus(power, audio_process_on_);
}

bool FxController::isAlwaysOnTop()
{
	return always_on_top_;
}

void FxController::setAlwaysOnTop(bool always_on_top)
{
	always_on_top_ = always_on_top;
	settings_.setBool("always_on_top", always_on_top);
	if (main_window_ != nullptr) main_window_->setAlwaysOnTop(always_on_top);
}

// Run value text: the quoted exe path plus --minimized. Pure, so it is tested without the registry.
std::wstring ezStartupRunValue(const std::wstring& exe_path)
{
	return L"\"" + exe_path + L"\" --minimized";
}

// The key that holds the Run value. A test sets EZ_SOUND_STARTUP_KEY_TEST=<name> to use
// HKCU\Software\EZSoundTest\<name> instead, so no test ever writes the real Run key.
std::wstring ezStartupRunKeyPath()
{
	const auto test_name = SystemStats::getEnvironmentVariable("EZ_SOUND_STARTUP_KEY_TEST", {});
	if (test_name.isNotEmpty())
	{
		return L"Software\\EZSoundTest\\" + std::wstring(test_name.toWideCharPointer());
	}
	return L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
}

static const wchar_t* const kRunValueName = L"EZ Sound";

// Returns false when the key or the value is missing.
bool ezStartupValueExists()
{
	HKEY hkey;
	if (RegOpenKeyEx(HKEY_CURRENT_USER, ezStartupRunKeyPath().c_str(), 0, KEY_QUERY_VALUE, &hkey) != ERROR_SUCCESS)
	{
		return false;
	}
	DWORD size = 0;
	auto result = RegQueryValueEx(hkey, kRunValueName, NULL, NULL, NULL, &size);
	RegCloseKey(hkey);
	return result == ERROR_SUCCESS && size > 0;
}

// Writes or removes the value under the key that ezStartupRunKeyPath names. Returns false on any API error.
bool ezStartupWriteValue(bool on, const std::wstring& exe_path)
{
	HKEY hkey;
	if (RegCreateKeyEx(HKEY_CURRENT_USER, ezStartupRunKeyPath().c_str(), 0, NULL, 0, KEY_SET_VALUE, NULL, &hkey, NULL) != ERROR_SUCCESS)
	{
		return false;
	}
	LSTATUS result;
	if (on)
	{
		auto value = ezStartupRunValue(exe_path);
		result = RegSetValueEx(hkey, kRunValueName, 0, REG_SZ, (const BYTE*)value.c_str(), DWORD((value.size() + 1) * sizeof(wchar_t)));
	}
	else
	{
		result = RegDeleteValue(hkey, kRunValueName);
		if (result == ERROR_FILE_NOT_FOUND)
		{
			result = ERROR_SUCCESS;
		}
	}
	RegCloseKey(hkey);
	return result == ERROR_SUCCESS;
}

bool FxController::isLaunchOnStartup()
{
	return ezStartupValueExists();
}

void FxController::setLaunchOnStartup(bool launch_on_startup)
{
	wchar_t path[MAX_PATH];
	GetModuleFileName(NULL, path, MAX_PATH);
	ezStartupWriteValue(launch_on_startup, path);
}
bool FxController::getListeningAnalyzerFrame(BJAnalyzerFrame& out) const
{
    if (audio_process_on_) return dfx_dsp_->getListeningAnalyzerFrame(out);
    out = {};
    return true;
}

void FxController::getSpectrumBandValues(Array<float>& band_values)
{
	float values[NUM_SPECTRUM_BANDS] = { 0 };

	dfx_dsp_->getListeningSpectrum(values, NUM_SPECTRUM_BANDS);

	band_values.clearQuick();
	for (auto i = 0; i < NUM_SPECTRUM_BANDS; i++)
	{
		if (audio_process_on_)
		{
			band_values.set(i, values[i]);
		}
		else
		{
			band_values.set(i, 0);
		}
	}
}

String FxController::FormatString(const String& format, const String& arg)
{
	wchar_t buffer[1024];

	swprintf_s(buffer, format.toWideCharPointer(), arg.toWideCharPointer());

	return String(buffer);
}
