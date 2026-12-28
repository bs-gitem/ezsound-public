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
#include "u_DfxDsp.h"
#include "codedefs.h"
#include "DfxSdk.h"
#include "dfxp.h"
#include "prelst.h"
#include "file.h"
#include "qnt.h"
#include <string>

#include "BinauralSyn.h"
#include "ptutil\dfxp\u_dfxp.h"
#include "com.h"
#include "dfxSharedUtil.h"
#include "GraphicEq.h"
#include "spectrum.h"
#include "SurroundSyn.h"
bool readDspSession(PT_HANDLE*, ez::dsp::SessionSettings&);
int preparePublicGraphicEq(PT_HANDLE*, realtype);

#define DFXG_REGISTRY_DFX_PRODUCT_NAME_WIDE		L"ezSoundDSP"
#define DFXG_DISPLAYED_DFX_PRODUCT_NAME_WIDE    L"FxSound"
#define DFXP_VENDOR_CODE_UNIVERSAL			  23

#define DFXG_MIN_USER_PRESET_INDEX				 99 /* 0 based number of min user preset (preset number 100) */
#define DFXG_MAX_PRESET_NAME_LENGTH              128
#define DFXG_NO_PROCESSING_PRESET                0
#define DFXG_DEFAULT_PRESET_INDEX                0 /* 0 based, i.e. index of 2 corresponds to preset number 3 */
#define DFXG_FREE_PRESET_MIN_INDEX               0 
#define DFXG_FREE_PRESET_MAX_INDEX               0


#define MIDI_MIN_VALUE          0
#define MIDI_MAX_VALUE          127

DfxDspPrivate::DfxDspPrivate(const wchar_t* settingsProduct)
{
	dfxp_handle_ = NULL;
	slout1_ = NULL;
	midi_to_rval_qnt_handle_ = NULL;
	rval_to_midi_qnt_handle_ = NULL;
	preset_list_handle_ = nullptr;
	fidelity_ = {};
	ambience_ = {};
	surround_ = {};
	dynamic_boost_ = {};
	bass_boost_ = {};
	headphone_on_ = 0;
	music_mode_ = DFX_UI_MUSIC_MODE_MUSIC2;
	for (auto& value : spectrumValues_)
		value.store(0.0f, std::memory_order_relaxed);

	swprintf(product_specific_.wcp_registry_product_name, PT_MAX_GENERIC_STRLEN, L"%s", settingsProduct);
	swprintf(product_specific_.wcp_displayed_product_name, PT_MAX_GENERIC_STRLEN, L"%s", DFXG_DISPLAYED_DFX_PRODUCT_NAME_WIDE);
	product_specific_.full_version = static_cast<float>(13.028);
	product_specific_.major_version = static_cast<int>(13.028);
	vendor_specific_.vendor_code = DFXP_VENDOR_CODE_UNIVERSAL;


	// Initialize the processing mode
	if (dfxpInit(&dfxp_handle_,
		const_cast<wchar_t*>(settingsProduct), 23,
		14, 1, IS_FALSE,
		IS_FALSE, 0,
		IS_FALSE,
		IS_FALSE,
		IS_FALSE, slout1_) != OKAY)
	{
		//return(NOT_OKAY);
	}

	// Make sure the vocal reduction is turned off 
	if (dfxpSetButtonValue(dfxp_handle_, DFX_UI_BUTTON_VOCAL_REDUCTION_ON, IS_FALSE) != OKAY)
	{
		//return(NOT_OKAY);
	}

	// From dfxg_InitStaticQnts() in dfxgQnt.cpp
	/*
	* Initalize the qnt handle for calculating the real value based
	* on a MIDI value.
	*/
	if (qntIToRInit(&(midi_to_rval_qnt_handle_), slout1_,
		MIDI_MIN_VALUE,
		MIDI_MAX_VALUE,
		DFX_UI_MIN_VALUE, DFX_UI_MAX_VALUE,
		IS_FALSE, 0,
		IS_FALSE, (realtype)0.0,
		IS_FALSE, QNT_RESPONSE_LINEAR) != OKAY)
	{
	}

	/*
	* Initialize the qnt handle for calculating the midi value
	* based on the real value.
	*/
	if (qntRToIInit(&(rval_to_midi_qnt_handle_), slout1_,
		DFX_UI_MIN_VALUE, DFX_UI_MAX_VALUE,
		MIDI_MIN_VALUE,
		MIDI_MAX_VALUE,
		IS_FALSE, 0,
		IS_FALSE) != OKAY)
	{
	}

	//return(OKAY);
}


DfxDspPrivate::~DfxDspPrivate()
{
	// So the thread/timer will not attempt to use this object while it's being destroyed.
	being_destroyed_ = true;
	
	// Free the prelst
	if (preset_list_handle_ != NULL)
	{
		if (prelstFreeUp(&(preset_list_handle_)) != OKAY)
		{
		}
	}
	// Free the midi to rval and visa versa qnt handles
	if (midi_to_rval_qnt_handle_ != NULL)
	{
		if (qntFreeUp(&(midi_to_rval_qnt_handle_)) != OKAY)
		{
		}
	}
	if (rval_to_midi_qnt_handle_ != NULL)
	{
		if (qntFreeUp(&(rval_to_midi_qnt_handle_)) != OKAY)
		{
		}
	}

	// Free dfxp handle
	dfxpFreeAll();
	free(dfxp_handle_);
	//*dfxp_handle_ = NULL;

	// Free the slout handle
	if (slout1_ != NULL)
		delete slout1_;
}

bool DfxDspPrivate::useRelaySettings()
{
	auto* handle = reinterpret_cast<dfxpHdlType*>(dfxp_handle_);
	if (!handle || !handle->fully_initialized || handle->processing_only || !handle->eq.graphicEq_hdl)
		return false;
	if (!sessionRead_)
		return false;
	handle->audioSession = &sessionSettings_;
	relaySettingsOnly_ = true;
	return true;
}


int DfxDspPrivate::processAudio(short int *si_input_samples, short int *si_output_samples, int i_num_sample_sets, int i_check_for_duplicate_buffers)
{
	// Apply DFX processing here using data and format vars above. Format will always be 32 bit floating point.
	if (dfxpUniversalModifySamples(dfxp_handle_, si_input_samples, si_output_samples, i_num_sample_sets, i_check_for_duplicate_buffers) != OKAY)
		return(NOT_OKAY);

	return OKAY;
}

int DfxDspPrivate::setSignalFormat(int i_bps, int i_nch, int i_srate, int i_valid_bits)
{
	if (dfxpUniversalSetSignalFormat(dfxp_handle_, i_bps, i_nch, i_srate, i_valid_bits) != OKAY)
		return(NOT_OKAY);

	return OKAY;
}


int DfxDspPrivate::applyBypassGain(float* pcm, int frames, int channels, int rate)
{
    if (channels != 1 && channels != 2 && channels != 6 && channels != 8) return OKAY;
    int eqEnabled = 0;
    if (dfxpEqGetProcessingOn(dfxp_handle_,DFXP_STORAGE_TYPE_MEMORY,&eqEnabled) != OKAY)
        return NOT_OKAY;
    if (!eqEnabled) return OKAY;
    PT_HANDLE* eq = nullptr;
    if (dfxpEqGetGraphicEqHdl(dfxp_handle_,&eq) != OKAY) return NOT_OKAY;
    return GraphicEqProcess_MasterGainOnly(eq,pcm,pcm,frames,channels,float(rate));
}

void DfxDspPrivate::powerOn(bool on)
{
	if (on)
	{
		if (dfxpSetButtonValue(dfxp_handle_, DFX_UI_BUTTON_BYPASS, 0) != OKAY)
		{
		}
	}
	else
	{
		if (dfxpSetButtonValue(dfxp_handle_, DFX_UI_BUTTON_BYPASS, 1) != OKAY)
		{
		}
	}
}

bool DfxDspPrivate::isPowerOn()
{
    int bypass=1;
    return dfxpGetButtonValue(dfxp_handle_, DFX_UI_BUTTON_BYPASS, &bypass)==OKAY && bypass==0;
}

float DfxDspPrivate::getEffectValue(DfxDsp::Effect effect)
{
	switch (effect)
	{
	case DfxDsp::Effect::Fidelity:
		return fidelity_.value;

	case DfxDsp::Effect::Ambience:
		return ambience_.value;

	case DfxDsp::Effect::Surround:
		return surround_.value;

	case DfxDsp::Effect::DynamicBoost:
		return dynamic_boost_.value;

	case DfxDsp::Effect::Bass:
		return bass_boost_.value;
	}

	return -1.0f;
}

void DfxDspPrivate::setEffectValue(DfxDsp::Effect effect, float value)
{
	if (!std::isfinite(value) || value < 0 || value > 10) return;
	int button;
	int knob;

	switch (effect)
	{
	case DfxDsp::Effect::Fidelity:
		button = DFX_UI_BUTTON_FIDELITY;
		knob = DFX_UI_KNOB_FIDELITY;
		fidelity_.value = (realtype)value / (realtype)10.0;
		break;

	case DfxDsp::Effect::Ambience:
		button = DFX_UI_BUTTON_AMBIENCE;
		knob = DFX_UI_KNOB_AMBIENCE;
		ambience_.value = (realtype)value / (realtype)10.0;
		break;

	case DfxDsp::Effect::Surround:
		button = DFX_UI_BUTTON_SURROUND;
		knob = DFX_UI_KNOB_SURROUND;
		surround_.value = (realtype)value / (realtype)10.0;
		break;

	case DfxDsp::Effect::DynamicBoost:
		button = DFX_UI_BUTTON_DYNAMIC_BOOST;
		knob = DFX_UI_KNOB_DYNAMIC_BOOST;
		dynamic_boost_.value = (realtype)value / (realtype)10.0;
		break;

	case DfxDsp::Effect::Bass:
		button = DFX_UI_BUTTON_BASS_BOOST;
		knob = DFX_UI_KNOB_BASS_BOOST;
		bass_boost_.value = (realtype)value / (realtype)10.0;
		break;

	default:
		return;
	}

	if (value != 0.0)
	{
		dfxpSetButtonValue(dfxp_handle_, button, 1);
	}
	else
	{
		dfxpSetButtonValue(dfxp_handle_, button, 0);
	}

	dfxpSetKnobValue(dfxp_handle_, knob, (realtype)value / (realtype)10.0, false);
}

unsigned long DfxDspPrivate::getTotalAudioProcessedTime()
{
	return processedTime_.load(std::memory_order_relaxed);
}

void DfxDspPrivate::resetTotalAudioProcessedTime()
{
	processedTime_.store(0, std::memory_order_relaxed);
	resetProcessedTime_.store(true, std::memory_order_release);
}

/*
 * 
 */
int DfxDspPrivate::dfxpFreeAll()
{
	struct dfxpHdlType *cast_handle;

	cast_handle = (struct dfxpHdlType *)(dfxp_handle_);

	if (cast_handle == NULL)
		return(OKAY);

	/* Free all the midi_to_dsp qnt handles */
	if (cast_handle->midi_to_dsp.fidelity_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.fidelity_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.spaciousness_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.spaciousness_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.ambience_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.ambience_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.dynamic_boost_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.dynamic_boost_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.bass_boost_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.bass_boost_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Fixed Aural Activation Specific */
	if (cast_handle->midi_to_dsp.aural_filter_gain_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.aural_filter_gain_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.aural_filter_a1_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.aural_filter_a1_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.aural_filter_a0_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.aural_filter_a0_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Fixed Reverb Specific */
	if (cast_handle->midi_to_dsp.room_size_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.room_size_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.damping_bandwidth_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.damping_bandwidth_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.rolloff_bandwidth_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.rolloff_bandwidth_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.motion_rate_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.motion_rate_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.motion_depth_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.motion_depth_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.screen_lex_main_knob3_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.screen_lex_main_knob3_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.screen_lex_main_knob4_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.screen_lex_main_knob4_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Fixed Optimizer Specific */
	if (cast_handle->midi_to_dsp.release_time_beta_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.release_time_beta_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.screen_opt_main_knob3_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.screen_opt_main_knob3_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Fixed Widener Specific */
	if (cast_handle->midi_to_dsp.dispersion_delay_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.dispersion_delay_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.wid_filter_gain_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.wid_filter_gain_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.wid_filter_a1_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.wid_filter_a1_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_dsp.wid_filter_a0_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.wid_filter_a0_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Delay specific */
	if (cast_handle->midi_to_dsp.dly_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_dsp.dly_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Free all the other qnt handles */
	if (cast_handle->real_to_midi_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->real_to_midi_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->midi_to_real_qnt_hdl != NULL)
	{
		if (qntFreeUp(&(cast_handle->midi_to_real_qnt_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Free the com handles */
	if (cast_handle->com_hdl_front != NULL)
	{
		if (comFreeUp(&(cast_handle->com_hdl_front)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->com_hdl_rear != NULL)
	{
		if (comFreeUp(&(cast_handle->com_hdl_rear)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->com_hdl_side != NULL)
	{
		if (comFreeUp(&(cast_handle->com_hdl_side)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->com_hdl_center != NULL)
	{
		if (comFreeUp(&(cast_handle->com_hdl_center)) != OKAY)
			return(NOT_OKAY);
	}

	if (cast_handle->com_hdl_subwoofer != NULL)
	{
		if (comFreeUp(&(cast_handle->com_hdl_subwoofer)) != OKAY)
			return(NOT_OKAY);
	}

	// Free EQ handle
	if (cast_handle->eq.graphicEq_hdl != NULL)
	{
		if (GraphicEqFreeUp(&(cast_handle->eq.graphicEq_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	// Free SurroundSyn handle
	if (cast_handle->SurroundSyn_hdl != NULL)
	{
		if (SurroundSynFreeUp(&(cast_handle->SurroundSyn_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Free the spectrum handle */
	if (cast_handle->spectrum.spectrum_hdl != NULL)
	{
		if (spectrumFreeUp(&(cast_handle->spectrum.spectrum_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Free the binauralSyn handle */
	if (cast_handle->BinauralSyn_hdl != NULL)
	{
		if (BinauralSynFreeUp(&(cast_handle->BinauralSyn_hdl)) != OKAY)
			return(NOT_OKAY);
	}

	/* Free shared memory library */
	if (cast_handle->hp_sharedUtil != NULL)
	{
		if (dfxSharedUtilFreeUp(&(cast_handle->hp_sharedUtil)) != OKAY)
			return(NOT_OKAY);
	}

	return(OKAY);
}

void DfxDspPrivate::getSpectrumBandValues(float* rp_band_values, int i_array_size)
{
    if (rp_band_values && i_array_size == DFXP_SPECTRUM_NUM_BANDS)
        for (int i = 0; i < i_array_size; ++i)
            rp_band_values[i] = spectrumValues_[i].load(std::memory_order_relaxed);
}

void DfxDspPrivate::initializeControlSettings()
{
	int changed = IS_FALSE;
	eqUpdateFromRegistry(&changed);
}

bool DfxDspPrivate::publishSettingsTo(DfxDspPrivate& worker, bool refreshSession)
{
	const auto* handle = reinterpret_cast<const dfxpHdlType*>(dfxp_handle_);
	if (!handle || !handle->fully_initialized || !handle->eq.graphicEq_hdl)
		return false;
	if (!relaySettingsOnly_ && (refreshSession || !sessionRead_))
		sessionRead_ = readDspSession(dfxp_handle_, sessionSettings_);
	if (!sessionRead_)
		return false;

	ez::dsp::Settings settings;
	settings.effectSettings = sessionSettings_;
	settings.bandCount = getNumEqBands();
	if (settings.bandCount < 1 || settings.bandCount > ez::dsp::Settings::maxBands)
		return false;

	int eqOn = IS_FALSE;
	if (dfxpEqGetProcessingOn(dfxp_handle_, DFXP_STORAGE_TYPE_MEMORY, &eqOn) != OKAY)
		return false;
	settings.eqOn = eqOn != IS_FALSE;
	settings.balance = getBalance();
	settings.normalization = getNormalization();
	settings.volumeLeveling = getVolumeLeveling();
	settings.masterGain = getMasterGain();
	settings.filterQ = getFilterQ();
	for (int i = 0; i < settings.bandCount; ++i)
		settings.bands[i] = {getEqBandFrequency(i), getEqBandBoostCut(i)};
	if (!settings.valid())
		return false;
	worker.settingsExchange_.publish(settings);
	return true;
}

bool DfxDspPrivate::beginWorkerFormat(int bits, int channels, int rate, int validBits, bool power)
{
	auto* handle = reinterpret_cast<dfxpHdlType*>(dfxp_handle_);
	if (!handle || !handle->fully_initialized || handle->processing_only ||
		rate < DFXP_MIN_SAMPLING_FREQ || rate > DFXP_MAX_SAMPLING_FREQ ||
		channels < 1 || channels > DFXP_MAX_NUM_CHANNELS ||
		(bits != 8 && bits != 16 && bits != 24 && bits != 32) ||
		validBits < 1 || validBits > bits)
		return false;

	handle->audioSession = &sessionSettings_;
	sessionSettings_.values[ez::dsp::SessionSettings::bypassAll] = !power;
	const bool rateChanged = handle->universal.last_called_srate != rate;
	if (!applyPendingSettings() || setSignalFormat(bits, channels, rate, validBits) != OKAY)
		return false;
	auto* eq = handle->eq.graphicEq_hdl;
	if (preparePublicGraphicEq(eq, static_cast<realtype>(rate)) != OKAY)
		return false;
	// A band beyond the old Nyquist frequency was inactive. Restore its requested gain.
	if (rateChanged)
		for (int i = 0; i < appliedSettings_.bandCount; ++i)
			if (GraphicEqSetBandBoostCut(eq, i + 1, appliedSettings_.bands[i].gain) != OKAY)
				return false;
	return true;
}

bool DfxDspPrivate::applyPendingSettings()
{
	if (resetProcessedTime_.exchange(false, std::memory_order_acquire))
		dfxpSetTotalAudioProcessedTime(dfxp_handle_, 0);

	ez::dsp::Settings settings;
	if (!settingsExchange_.take(settings))
		return true;

	auto* handle = reinterpret_cast<dfxpHdlType*>(dfxp_handle_);
	auto* eq = handle->eq.graphicEq_hdl;
	const auto& previous = appliedSettings_;
	const bool layoutChanged = settings.bandCount != previous.bandCount;
	const bool qChanged = settings.filterQ != previous.filterQ;
	if (layoutChanged && GraphicEqSetNumBands(eq, settings.bandCount) != OKAY)
		return false;
	if (qChanged)
		GraphicEqSetFilterQ(eq, settings.filterQ);

	for (int i = 0; i < settings.bandCount; ++i)
	{
		const auto& band = settings.bands[i];
		const auto& last = previous.bands[i];
		const bool frequencyChanged = layoutChanged || qChanged || band.frequency != last.frequency;
		if (frequencyChanged &&
			GraphicEqSetBandFreq(eq, i + 1, band.frequency) != OKAY)
			return false;
		if ((frequencyChanged || band.gain != last.gain) &&
			GraphicEqSetBandBoostCut(eq, i + 1, band.gain) != OKAY)
			return false;
	}
	if ((layoutChanged || qChanged) && GraphicEqReCalcAllBandCoeffs(eq) != OKAY)
		return false;

	if (settings.balance != previous.balance) GraphicEqSetBalance(eq, settings.balance);
	if (settings.normalization != previous.normalization) GraphicEqSetNormalization(eq, settings.normalization);
	if (settings.volumeLeveling != previous.volumeLeveling) GraphicEqSetVolumeLeveling(eq, settings.volumeLeveling);
	if (settings.masterGain != previous.masterGain) GraphicEqSetMasterGain(eq, settings.masterGain);
	if (dfxpEqSetProcessingOn(dfxp_handle_, DFXP_STORAGE_TYPE_MEMORY, settings.eqOn) != OKAY)
		return false;

	// Power ramps own bypass independently of effect parameter edits.
	settings.effectSettings.values[ez::dsp::SessionSettings::bypassAll] =
		sessionSettings_.values[ez::dsp::SessionSettings::bypassAll];
	if (settings.effectSettings.values != sessionSettings_.values)
	{
		sessionSettings_ = settings.effectSettings;
		if (dfxpCommunicateAllNonFixed(dfxp_handle_, IS_FALSE) != OKAY)
			return false;
	}
	appliedSettings_ = settings;
	return true;
}

void DfxDspPrivate::publishMeters()
{
	unsigned long time = 0;
	if (dfxpGetTotalAudioProcessedTime(dfxp_handle_, &time) == OKAY)
		processedTime_.store(time, std::memory_order_relaxed);

	float spectrum[DFXP_SPECTRUM_NUM_BANDS]{};
	if (dfxpSpectrumGetBandValues(dfxp_handle_, spectrum, DFXP_SPECTRUM_NUM_BANDS) == OKAY)
		for (int i = 0; i < DFXP_SPECTRUM_NUM_BANDS; ++i)
			spectrumValues_[i].store(spectrum[i], std::memory_order_relaxed);
}
