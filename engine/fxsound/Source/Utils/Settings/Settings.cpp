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

#include "Settings.h"
#include "../../DataFolder.h"
#include <Windows.h>
#include <wincrypt.h>

namespace
{
	bool readWhole(const juce::File& file, juce::MemoryBlock& bytes)
	{
		bytes.reset();
		juce::FileInputStream input(file);
		if (!input.openedOk()) return false;
		const auto size = input.getTotalLength();
		input.readIntoMemoryBlock(bytes);
		return !input.getStatus().failed() && static_cast<juce::int64>(bytes.getSize()) == size;
	}

	bool holds(const juce::File& file, const juce::MemoryBlock& bytes)
	{
		juce::MemoryBlock found;
		return readWhole(file, found) && found == bytes;
	}

	// A complete, checked copy beside the file, under a name no earlier copy has.
	bool keepCopy(const juce::File& file, const juce::MemoryBlock& bytes)
	{
		const auto folder = file.getParentDirectory();
		const auto name = file.getFileNameWithoutExtension() + ".invalid";
		const auto extension = file.getFileExtension();
		for (const auto& earlier : folder.findChildFiles(juce::File::findFiles, false, name + "*" + extension))
			if (holds(earlier, bytes)) return true;

		const auto copy = folder.getNonexistentChildFile(name, extension, false);
		juce::TemporaryFile pending(copy);
		{
			juce::FileOutputStream output(pending.getFile());
			if (!output.openedOk() || !output.write(bytes.getData(), bytes.getSize())) return false;
			output.flush();
			if (output.getStatus().failed()) return false;
		}
		// No replace flag: an existing file is never overwritten.
		return holds(pending.getFile(), bytes)
			&& MoveFileExW(pending.getFile().getFullPathName().toWideCharPointer(), copy.getFullPathName().toWideCharPointer(), MOVEFILE_WRITE_THROUGH);
	}

	// For a file that exists and did not load. Returns empty when saving is safe, else the message for the user.
	juce::String keepDamagedSettings(juce::PropertiesFile& settings)
	{
		const auto file = settings.getFile();
		if (!file.existsAsFile()) return {};

		juce::MemoryBlock bytes;
		bool read = false;
		for (int attempt = 0; attempt < 5 && !read; ++attempt)
		{
			if (attempt > 0) juce::Thread::sleep(100);
			read = readWhole(file, bytes);
			if (settings.reload()) return {}; // another program held it for a moment
		}
		if (read && keepCopy(file, bytes)) return {};

		return juce::String(read ? "EZ Sound could not read its settings file or make a copy of it:\n"
		                         : "EZ Sound could not open its settings file:\n")
			+ file.getFullPathName()
			+ "\n\nThe file is unchanged. Changes to these settings are not saved now.\n"
			+ (read ? "Close EZ Sound, move this file to another folder, then start EZ Sound again."
			        : "Close any program that uses this file, then close and start EZ Sound again.");
	}
}

FxSound::Settings::Settings()
{
	PropertiesFile::Options options;
	const String properties_xml = R"(
		<PROPERTIES>
			<VALUE name="power" val="1"/>
			<VALUE name="preset" val="EZ - Everyday TV"/>
		</PROPERTIES>
    )";

	options.applicationName = FxSound::APPLICATION_NAME;
	options.folderName = ::ezs::dataFolderIsRedirected() ? ::ezs::engineDataFolder().getFullPathName() : String(FxSound::SETTINGS_FOLDER); // an absolute folderName wins in PropertiesFile::getDefaultFile
	options.filenameSuffix = FxSound::SECURE_EXTN;
	options.doNotSave = SystemStats::getEnvironmentVariable("EZSOUND_TEST_DSP_MODEL", {}) == "1";
	app_secure_properties_.setStorageParameters(options);

	options.filenameSuffix = FxSound::SETTINGS_EXTN;
	app_user_properties_.setStorageParameters(options);
	user_settings_ = app_user_properties_.getUserSettings();
	// Before anything can save: a damaged file keeps a copy, or this run does not save.
	if (!user_settings_->isValidFile())
	{
		load_problem_ = keepDamagedSettings(*user_settings_);
		if (load_problem_.isNotEmpty())
		{
			options.doNotSave = true;
			app_user_properties_.closeFiles(); // new options take effect only on a new open
			app_user_properties_.setStorageParameters(options);
			user_settings_ = app_user_properties_.getUserSettings();
		}
	}

	options.doNotSave = true;	
	app_default_properties_.setStorageParameters(options);
	auto common_settings = app_default_properties_.getCommonSettings(false);
	if (common_settings == nullptr || common_settings->getAllProperties().size() == 0)
	{
		std::unique_ptr<XmlElement> default_properties = XmlDocument::parse(properties_xml);
		default_settings_.restoreFromXml(*default_properties);
		user_settings_->setFallbackPropertySet(&default_settings_);
	}
	else
	{
		default_settings_ = *common_settings;
		user_settings_->setFallbackPropertySet(&default_settings_);
	}
}

FxSound::Settings::~Settings()
{
}

String FxSound::Settings::getString(StringRef key) noexcept
{
	return user_settings_->getValue(key);
}

int FxSound::Settings::getInt(StringRef key, int default_value) noexcept
{
	return user_settings_->getIntValue(key, default_value);
}

double FxSound::Settings::getDouble(StringRef key) noexcept
{
	return user_settings_->getDoubleValue(key);
}

bool FxSound::Settings::getBool(StringRef key, bool default_value) noexcept
{
	return user_settings_->getBoolValue(key, default_value);
}

juce::var FxSound::Settings::getJson(juce::StringRef key) noexcept
{
	if (user_settings_ == nullptr)
		return {};

	auto json = user_settings_->getValue(key);

	return json.isNotEmpty() ? juce::JSON::parse(json) : juce::var{};
}

void FxSound::Settings::setString(StringRef key, String value, bool default) noexcept
{
    if (default)
    {
        default_settings_.setValue(key, value);
    }
    else
    {
        user_settings_->setValue(key, value);
    }	
}

void FxSound::Settings::setInt(StringRef key, int value, bool default) noexcept
{
    if (default)
    {
        default_settings_.setValue(key, value);
    }
    else
    {
        user_settings_->setValue(key, value);
    }
}

void FxSound::Settings::setDouble(StringRef key, double value, bool default) noexcept
{
    if (default)
    {
        default_settings_.setValue(key, value);
    }
    else
    {
        user_settings_->setValue(key, value);
    }
}

void FxSound::Settings::setBool(StringRef key, bool value, bool default) noexcept
{
    if (default)
    {
        default_settings_.setValue(key, value);
    }
    else
    {
        user_settings_->setValue(key, value);
    }
}

void FxSound::Settings::setJson(juce::StringRef key, const juce::var& json) noexcept
{
	user_settings_->setValue(key, juce::JSON::toString(json));
}
