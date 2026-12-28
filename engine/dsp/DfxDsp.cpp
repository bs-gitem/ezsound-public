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
#include "DfxDsp.h"
#include "BJAnalyzer.h"
constexpr double BJAnalyzer::centers[31];
#include "u_DfxDsp.h"
#include "EZEffectTransition.h"
#include <algorithm>
#include <memory>

DfxDsp::DfxDsp(const wchar_t* settingsProduct)
{
    auto control = std::make_unique<DfxDspPrivate>(settingsProduct);
    auto worker = std::make_unique<DfxDspPrivate>(settingsProduct);
    auto analyzer = std::make_unique<BJAnalyzer>();
    control->initializeControlSettings();
    data_ = control.release();
    workerData_ = worker.release();
    analyzer_ = analyzer.release();
    enginePower_ = data_->isPowerOn();
    requestedPower_.store(enginePower_);
    publishSettings(true);
}


DfxDsp::~DfxDsp()
{
    delete analyzer_;
    delete workerData_;
    delete data_;
}

bool DfxDsp::useRelaySettings()
{
    return data_->useRelaySettings();
}

void DfxDsp::powerOn(bool on)
{
    if (requestedPower_.load() != on)
        data_->powerOn(on);
    requestedPower_.store(on);
}

void DfxDsp::applyPower(bool on)
{
    if (enginePower_ == on) return;
    workerData_->powerOn(on);
    enginePower_ = on;
}

bool DfxDsp::isPowerOn()
{
    return requestedPower_.load();
}

float DfxDsp::getEffectValue(Effect effect)
{
	return data_->getEffectValue(effect);
}

void DfxDsp::setEffectValue(Effect effect, float value)
{
	data_->setEffectValue(effect, value);
    publishSettings(true);
}

int DfxDsp::loadPreset(std::wstring preset_file_full_path)
{
    const int result = data_->loadPreset(preset_file_full_path);
    return result == OKAY && publishSettings(true) ? OKAY : NOT_OKAY;
}

int DfxDsp::savePreset(std::wstring preset_name, std::wstring preset_file_full_path)
{
	return data_->savePreset(preset_name, preset_file_full_path);
}

int DfxDsp::exportPreset(std::wstring preset_source_file_full_path, std::wstring preset_name, std::wstring preset_export_path)
{
	return data_->exportPreset(preset_source_file_full_path, preset_name, preset_export_path);
}

void DfxDsp::eqOn(bool on)
{
	data_->eqOn(on);
    publishSettings(true);
}

int DfxDsp::getNumEqBands()
{
	return data_->getNumEqBands();
}

DfxPreset DfxDsp::getPresetInfo(std::wstring preset_file_full_path)
{
	return data_->getPresetInfo(preset_file_full_path);
}

unsigned long DfxDsp::getTotalAudioProcessedTime()
{
    return workerData_->getTotalAudioProcessedTime();
}

void DfxDsp::resetTotalAudioProcessedTime()
{
    workerData_->resetTotalAudioProcessedTime();
}

int DfxDsp::setSignalFormat(int bits, int channels, int rate, int validBits)
{
    // Called only with the audio worker stopped, or by an offline renderer.
    formatPrepared_ = false;
    if (!publishSettings(true) ||
        !workerData_->beginWorkerFormat(bits, channels, rate, validBits, enginePower_))
        return NOT_OKAY;
    const auto result = OKAY;
    if (streamRate_ != rate || streamChannels_ != channels || streamBits_ != bits) {
        const auto oldFrames = transitionFrames_;
        transitionFrames_ = bits == 32 && channels >= 1 && channels <= 8 && rate > 0
            ? (rate - 1) / 200 + 1 : 0;
        wetFrames_ = oldFrames > 0 ? int((int64_t(wetFrames_) * transitionFrames_) / oldFrames)
                                   : enginePower_ ? transitionFrames_ : 0;
        bypassBuffer_.resize(size_t(transitionFrames_) * (transitionFrames_ ? channels : 0));
        streamRate_ = rate;
        streamChannels_ = channels;
        streamBits_ = bits;
    }
    formatPrepared_ = true;
    return result;
}

int DfxDsp::processAudio(short int* input, short int* output, int frames, int detectDuplicates)
{
    if (!formatPrepared_ || !workerData_->applyPendingSettings())
        return NOT_OKAY;
    const bool enable = requestedPower_.load();
    if (!transitionFrames_ || frames <= 0) {
        applyPower(enable);
        const auto result = workerData_->processAudio(input, output, frames, detectDuplicates);
        workerData_->publishMeters();
        return result;
    }
    if (enable) applyPower(true);
    auto* dry = reinterpret_cast<float*>(input);
    auto* pcm = reinterpret_cast<float*>(output);
    const int change = enable ? transitionFrames_ - wetFrames_ : wetFrames_;
    const int ramp = (std::min)(frames, change);
    const auto channels = streamChannels_;
    auto process = [&](int offset, int count) {
        auto* in = reinterpret_cast<short*>(dry + offset * channels);
        auto* out = reinterpret_cast<short*>(pcm + offset * channels);
        return workerData_->processAudio(in,out,count,detectDuplicates);
    };
    if (ramp > 0) {
        // Use the same gain-only path as the settled bypass. This preserves
        // master gain and also handles in-place buffers without aliasing dry samples.
        std::copy_n(dry,ramp * channels,bypassBuffer_.data());
        auto result = workerData_->applyBypassGain(bypassBuffer_.data(),ramp,channels,streamRate_);
        if (result != OKAY) return result;
        result = process(0,ramp);
        if (result != OKAY) return result;
        const int direction = enable ? 1 : -1;
        for (int frame=0; frame<ramp; ++frame) {
            wetFrames_ += direction;
            const auto wet = float(wetFrames_) / float(transitionFrames_);
            for (int ch=0; ch<channels; ++ch) {
                const int i = frame * channels + ch;
                pcm[i] = ezEffectBlend(bypassBuffer_[i],pcm[i],wet);
            }
        }
    }
    if (!enable && wetFrames_ == 0) applyPower(false);
    const auto result = ramp == frames ? OKAY : process(ramp,frames-ramp);
    if (result == OKAY) analyzer_->process(pcm,frames,channels,streamRate_);
    workerData_->publishMeters();
    return result;
}

float DfxDsp::getBalance()
{
	return data_->getBalance();
}

void DfxDsp::setBalance(float gain_db)
{
	data_->setBalance(gain_db);
    publishSettings();
}

float DfxDsp::getNormalization()
{
	return data_->getNormalization();
}

void DfxDsp::setNormalization(float gain_db)
{
	data_->setNormalization(gain_db);
    publishSettings();
}

float DfxDsp::getVolumeLeveling()
{
	return data_->getVolumeLeveling();
}

void DfxDsp::setVolumeLeveling(float gain_db)
{
	data_->setVolumeLeveling(gain_db);
    publishSettings();
}

float DfxDsp::getMasterGain()
{
	return data_->getMasterGain();
}

void DfxDsp::setMasterGain(float gain_db)
{
	data_->setMasterGain(gain_db);
    publishSettings();
}

float DfxDsp::getFilterQ()
{
	return data_->getFilterQ();
}

void DfxDsp::setFilterQ(float q_multiplier)
{
	data_->setFilterQ(q_multiplier);
    publishSettings();
}

void DfxDsp::setNumBands(int num_bands)
{
	data_->setNumBands(num_bands);
    publishSettings();
}

float DfxDsp::getEqBandFrequency(int band_num)
{
	return data_->getEqBandFrequency(band_num);
}

void DfxDsp::setEqBandFrequency(int band_num, float freq)
{
    data_->setEqBandFrequency(band_num, freq);
    publishSettings();
}

void DfxDsp::getEqBandFrequencyRange(int band_num, float* min_freq, float* max_freq)
{
    data_->getEqBandFrequencyRange(band_num, min_freq, max_freq);
}

float DfxDsp::getEqBandBoostCut(int band_num)
{
	return data_->getEqBandBoostCut(band_num);
}

void DfxDsp::setEqBandBoostCut(int band_num, float boost)
{
	data_->setEqBandBoostCut(band_num, boost);
    publishSettings();
}

void DfxDsp::getSpectrumBandValues(float* rp_band_values, int i_array_size)
{
    workerData_->getSpectrumBandValues(rp_band_values, i_array_size);
}


void DfxDsp::getListeningSpectrum(float* out,int n){analyzer_->read(out,n);}
bool DfxDsp::getListeningAnalyzerFrame(BJAnalyzerFrame& out) const {return analyzer_->readFrame(out);}
bool DfxDsp::publishSettings(bool refreshSession)
{
    return data_->publishSettingsTo(*workerData_, refreshSession);
}
