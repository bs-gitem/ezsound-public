/*
FxSound
Copyright (C) 2025  FxSound LLC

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
// The build copies the edition header into the upstream application's Source directory.
#define EZ_DSP_EDITION_HEADER "../../../fxsound/Source/EZEdition.h"
#include EZ_DSP_EDITION_HEADER
#undef EZ_DSP_EDITION_HEADER
#include "codedefs.h"

/* Standard includes */
#include <dos.h>
#include <conio.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cwchar>
#include <windows.h>

#include "slout.h"
#include "file.h"
#include "mry.h"
#include "vals.h"
#include "pstr.h"
#include "pt_defs.h"
// This private header is supplied alongside the pinned VALS source.
#define EZ_VALS_PRIVATE_HEADER "U_vals.h"
#include EZ_VALS_PRIVATE_HEADER
#undef EZ_VALS_PRIVATE_HEADER
#include <string>
#include "GraphicEq.h"
#define EZ_VALS_GRAPHIC_EQ_HEADER "../DspUtil/GraphicEq/u_GraphicEq.h"
#include EZ_VALS_GRAPHIC_EQ_HEADER
#undef EZ_VALS_GRAPHIC_EQ_HEADER

#define LINE_LENGTH 128

/*
 * FUNCTION: valsSave()
 * DESCRIPTION:
 *   Save the handle to the passed file in the passed fullpath directory.
 */
namespace {
bool writePreset(FILE* stream, const valsHdlType& vals)
{
	bool ok = true;
	const auto print = [&](const char* format, auto... values) {
		if (ok)
			ok = fprintf(stream, format, values...) >= 0;
	};
	const auto printText = [&](wchar_t* value) {
		if (value == nullptr)
			print("\n");
		else if (ok)
		{
			char* utf8 = nullptr;
			int length = 0;
			ok = pstrCovertWideCharStringToUTF8String_WithAlloc(value, &utf8, &length) == OKAY;
			if (ok)
				print("%s\n", utf8);
			free(utf8);
		}
	};

	print("CLASS1 : Effect Type\n");
	print("%g: Version\n", vals.file_version);
	printText(vals.wcp_comment);
	if (vals.file_version > 1.0)
		print("%d: Double Params Flag\n", vals.double_params);
	print("%d: Total number of elements\n", vals.total_num_elements);

	for (int param = 0; param < VALS_NUM_MAIN_PARAMS; ++param)
	{
		print("%d: Main %d\n", vals.main_params[param], param);
		if (vals.double_params)
			print("%d: Main_2 %d\n", vals.main_params_2[param], param);
	}
	for (int element = 0; element < vals.total_num_elements; ++element)
	{
		print("%d: Element Number\n", element);
		for (int param = 0; param < VALS_NUM_ELEMENT_PARAMS; ++param)
		{
			print("   %d: Param %d\n", vals.element_params[element][param], param);
			if (vals.double_params)
				print("   %d: Param_2 %d\n", vals.element_params_2[element][param], param);
		}
	}

	const auto& app = vals.app_depend;
	print("%d: Number of Application Dependent Integers\n", app.num_ints);
	print("%d: Number of Application Dependent Reals\n", app.num_reals);
	print("%d: Number of Application Dependent Strings\n", app.num_strings);
	for (int i = 0; i < app.num_ints; ++i)
		print("%d: Integer[%d]\n", app.int_vals[i], i);
	for (int i = 0; i < app.num_reals; ++i)
		print("%g: Real[%d]\n", app.real_vals[i], i);
	for (int i = 0; i < app.num_strings; ++i)
	{
		print("String[%d]:\n", i);
		printText(app.wcpp_strings[i]);
	}

	if (ok && vals.hp_graphicEq != nullptr)
	{
		int bands = 0;
		if (GraphicEqGetNumBands(vals.hp_graphicEq, &bands) != OKAY)
			return false;
		print("%d: Number of EQ Bands\n", bands);
		print("%d: On/Off Flag\n", vals.i_eq_on);
		for (int band = 1; ok && band <= bands; ++band)
		{
			realtype frequency, gain;
			if (GraphicEqGetBandCenterFrequency(vals.hp_graphicEq, band, &frequency) != OKAY ||
				GraphicEqGetBandBoostCut(vals.hp_graphicEq, band, &gain) != OKAY)
				return false;
			print("Band %d\n", band);
			print("   %g: CF\n", frequency);
			print("   %g: Boost/Cut\n", gain);
		}
	}
	return ok;
}
}

int PT_DECLSPEC valsSave(PT_HANDLE* handle, wchar_t* directory, wchar_t* filename)
{
	if (handle == nullptr || directory == nullptr || *directory == L'\0' ||
		filename == nullptr || *filename == L'\0' || wcspbrk(filename, L"<>:\"/\\|?*\r\n") != nullptr)
		return NOT_OKAY;

	const auto target = std::wstring(directory) + L"\\" + filename;
	wchar_t temporary[MAX_PATH]{};
	if (GetTempFileNameW(directory, L"ezs", 0, temporary) == 0)
		return NOT_OKAY;

	FILE* stream = nullptr;
	bool complete = false;
	if (_wfopen_s(&stream, temporary, L"w") == 0)
	{
		const bool written = writePreset(stream, *reinterpret_cast<const valsHdlType*>(handle));
		const bool flushed = fflush(stream) == 0;
		const bool closed = fclose(stream) == 0;
		complete = written && flushed && closed &&
			MoveFileExW(temporary, target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
	}
	if (!complete)
		DeleteFileW(temporary);
	return complete ? OKAY : NOT_OKAY;
}

/*
 * FUNCTION: valsCalcDateStrings()
 * DESCRIPTION:
 *   Fills in the first passed sting with an 11 character unique filename
 *   based on the current date and time.  The format is as follows:
 *
 *   DDMMYYSS.SSS  (The SS.SSS part is the number of seconds since
 *                  midnight.  It will befrom 0 - 86400)
 *
 *   The second string is filled in with a formatted representation of
 *   the date and time (eg. Sun Jan 3 15:14:13 1988)
 */
int PT_DECLSPEC valsCalcDateStrings(wchar_t *wcp_filename, wchar_t *wcp_formatted)
{
	time_t time_structure;
	struct tm *tm_struct_ptr;
	long seconds;
	wchar_t wcp_short_sec_str[8];
	wchar_t wcp_sec_str[8];
	wchar_t wcp_date_str[8];
	int length;

	/* Get the current time */
	time(&time_structure);
	tm_struct_ptr = localtime(&time_structure);
	mktime(tm_struct_ptr);

	/* Fill in formatted string */
	if (wcsftime(wcp_formatted, 24, L"%m/%d/%y %H:%M:%S", tm_struct_ptr) == 0)
		return(NOT_OKAY);

	/* Calculate number of seconds since midnight */
	seconds = (long)(tm_struct_ptr->tm_hour * 3600L) +
				 (long)(tm_struct_ptr->tm_min * 60L) +
				 (long)(tm_struct_ptr->tm_sec);

	if (wcsftime(wcp_date_str, 16, L"%m%d%y", tm_struct_ptr) == 0)
		return(NOT_OKAY);

	/*
	 * Fill in the five characters of the seconds portion of the string.
	 * This is tricky because we want to fill in leading 0's.  For example
	 * If seconds are only 12 we want it to be 00012.
	 */
	swprintf(wcp_short_sec_str, L"%ld", seconds);
	length = (int)wcslen(wcp_short_sec_str);
	if (length == 5)
		swprintf(wcp_sec_str, L"%c%c.%c%c%c",
			wcp_short_sec_str[0], wcp_short_sec_str[1],
			wcp_short_sec_str[2], wcp_short_sec_str[3], wcp_short_sec_str[4]);
	else if (length == 4)
		swprintf(wcp_sec_str, L"0%c.%c%c%c",
			wcp_short_sec_str[0], wcp_short_sec_str[1],
			wcp_short_sec_str[2], wcp_short_sec_str[3]);
	else if (length == 3)
		swprintf(wcp_sec_str, L"00.%c%c%c",
			wcp_short_sec_str[0], wcp_short_sec_str[1],
			wcp_short_sec_str[2]);
	else if (length == 2)
		swprintf(wcp_sec_str, L"00.0%c%c",
			wcp_short_sec_str[0], wcp_short_sec_str[1]);
	else if (length == 1)
		swprintf(wcp_sec_str, L"00.00%c",
			wcp_short_sec_str[0]);
	else if (length == 0)
		swprintf(wcp_sec_str, L"00.000");

	swprintf(wcp_filename, L"%s%s", wcp_date_str, wcp_sec_str);

	return(OKAY);
}

namespace {
constexpr int MAX_PRESET_APP_ITEMS = 256;
constexpr int MAX_PRESET_EQ_BANDS = 31;

bool readPresetLine(FILE* stream, char (&line)[LINE_LENGTH])
{
	size_t length = 0;
	int next;
	while ((next = fgetc(stream)) != '\n' && next != EOF)
	{
		if (next == '\0' || length == sizeof(line) - 1)
			return false;
		line[length++] = static_cast<char>(next);
	}
	if (next == EOF && (length == 0 || ferror(stream)))
		return false;
	if (length > 0 && line[length - 1] == '\r')
		--length;
	line[length] = '\0';
	return true;
}

// Overloads, because DfxDsp.vcxproj compiles as C++14 (no if constexpr).
bool parsePresetNumber(const char* line, char** end, int& value)
{
	const long parsed = strtol(line, end, 10);
	if (parsed < INT_MIN || parsed > INT_MAX)
		return false;
	value = static_cast<int>(parsed);
	return true;
}

bool parsePresetNumber(const char* line, char** end, realtype& value)
{
	value = strtof(line, end);
	return std::isfinite(value);
}

template <typename Number>
bool readPresetNumber(FILE* stream, Number& value)
{
	char line[LINE_LENGTH];
	if (!readPresetLine(stream, line))
		return false;

	char* end = nullptr;
	errno = 0;
	if (!parsePresetNumber(line, &end, value))
		return false;
	return end != line && errno != ERANGE &&
		(*end == '\0' || *end == ':' || *end == ' ' || *end == '\t');
}

bool readPresetAppCount(FILE* stream, int& count)
{
	return readPresetNumber(stream, count) && count >= 0 && count <= MAX_PRESET_APP_ITEMS;
}

int parsePreset(FILE* stream, valsHdlType& vals)
{
	char line[LINE_LENGTH];
	if (!readPresetLine(stream, line) || // Effect type
		!readPresetNumber(stream, vals.file_version) ||
		!readPresetLine(stream, line)) // UTF-8 comment
		return NOT_OKAY_NO_BREAK;

	wchar_t comment[LINE_LENGTH];
	const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line, -1, comment, LINE_LENGTH);
	if (length == 0)
		return NOT_OKAY_NO_BREAK;
	vals.wcp_comment = static_cast<wchar_t*>(calloc(static_cast<size_t>(length), sizeof(wchar_t)));
	if (vals.wcp_comment == nullptr)
		return NOT_OKAY;
	wmemcpy(vals.wcp_comment, comment, static_cast<size_t>(length));

	// Version 1 has no double-parameter flag. The zeroed handle defaults to false.
	if (vals.file_version > 1.0 && !readPresetNumber(stream, vals.double_params))
		return NOT_OKAY_NO_BREAK;

	vals.param_set = VALS_PARAM_SET_1;
	if (!readPresetNumber(stream, vals.total_num_elements) ||
		vals.total_num_elements < 0 || vals.total_num_elements > VALS_MAX_NUM_ELEMENTS)
		return NOT_OKAY_NO_BREAK;

	for (int param = 0; param < VALS_NUM_MAIN_PARAMS; ++param)
	{
		if (!readPresetNumber(stream, vals.main_params[param]) ||
			(vals.double_params && !readPresetNumber(stream, vals.main_params_2[param])))
			return NOT_OKAY_NO_BREAK;
	}

	for (int element = 0; element < vals.total_num_elements; ++element)
	{
		int number;
		if (!readPresetNumber(stream, number) || number != element)
			return NOT_OKAY_NO_BREAK;
		for (int param = 0; param < VALS_NUM_ELEMENT_PARAMS; ++param)
		{
			if (!readPresetNumber(stream, vals.element_params[element][param]) ||
				(vals.double_params && !readPresetNumber(stream, vals.element_params_2[element][param])))
				return NOT_OKAY_NO_BREAK;
		}
	}

	int num_ints, num_reals, num_strings;
	if (!readPresetAppCount(stream, num_ints) ||
		!readPresetAppCount(stream, num_reals) ||
		!readPresetAppCount(stream, num_strings))
		return NOT_OKAY_NO_BREAK;

	auto* handle = reinterpret_cast<PT_HANDLE*>(&vals);
	const int allocation = valsInitAppDependentInfo(handle, num_ints, num_reals, num_strings);
	if (allocation != OKAY)
	{
		// The allocator can set the count before failing. valsFreeUp walks the string array.
		if (vals.app_depend.wcpp_strings == nullptr)
			vals.app_depend.num_strings = 0;
		return allocation;
	}

	for (int index = 0; index < num_ints; ++index)
		if (!readPresetNumber(stream, vals.app_depend.int_vals[index]))
			return NOT_OKAY_NO_BREAK;
	for (int index = 0; index < num_reals; ++index)
		if (!readPresetNumber(stream, vals.app_depend.real_vals[index]))
			return NOT_OKAY_NO_BREAK;
	for (int index = 0; index < num_strings; ++index)
	{
		wchar_t value[LINE_LENGTH];
		if (!readPresetLine(stream, line) || // String label
			!readPresetLine(stream, line) ||
			mbstowcs(value, line, LINE_LENGTH) == static_cast<size_t>(-1))
			return NOT_OKAY_NO_BREAK;
		const int stored = valsSetAppDependentString(handle, index, value);
		if (stored != OKAY)
			return stored;
	}

	if (vals.file_version >= 9)
	{
		int bands;
		if (!readPresetNumber(stream, bands) || bands < 1 ||
			bands > MAX_PRESET_EQ_BANDS || bands > GRAPHIC_EQ_MAX_NUM_BANDS ||
			!readPresetNumber(stream, vals.i_eq_on))
			return NOT_OKAY_NO_BREAK;

		const int created = GraphicEqNew(&vals.hp_graphicEq, bands, vals.i_trace_mode, vals.slout_hdl);
		if (created != OKAY)
			return created;

		for (int band = 1; band <= bands; ++band)
		{
			realtype frequency, gain;
			if (!readPresetLine(stream, line) || // Band label
				!readPresetNumber(stream, frequency) ||
				!readPresetNumber(stream, gain))
				return NOT_OKAY_NO_BREAK;
			if (GraphicEqSetBandBoostCut(vals.hp_graphicEq, band, gain) != OKAY ||
				GraphicEqSetBandFreq(vals.hp_graphicEq, band, frequency) != OKAY)
				return NOT_OKAY_NO_BREAK;
		}
	}

	return OKAY;
}
}

/*
 * FUNCTION: valsRead()
 * DESCRIPTION:
 *   Read in and allocate a new vals handle from the past file location.
 */
int PT_DECLSPEC valsRead(wchar_t *wcp_file_path, int i_trace_mode, CSlout *hp_slout, PT_HANDLE **hpp_vals)
{
	*hpp_vals = NULL;
	if (wcp_file_path == NULL)
		return NOT_OKAY;
	if (*wcp_file_path == L'\0')
		return NOT_OKAY_NO_BREAK;

	FILE* stream = nullptr;
	if (_wfopen_s(&stream, wcp_file_path, L"r") != 0)
		return NOT_OKAY_NO_BREAK;

	auto* vals = static_cast<valsHdlType*>(calloc(1, sizeof(valsHdlType)));
	if (vals == nullptr)
	{
		fclose(stream);
		return NOT_OKAY;
	}

	vals->slout_hdl = hp_slout;
	vals->i_trace_mode = i_trace_mode;
	if (i_trace_mode && hp_slout != nullptr)
	{
		swprintf(vals->wcp_msg1, sizeof(vals->wcp_msg1) / sizeof(wchar_t),
			L"valsRead(): Entered, wcp_file_path = %ls", wcp_file_path);
		hp_slout->Message_Wide(FIRST_LINE, vals->wcp_msg1);
	}

	const int result = parsePreset(stream, *vals);
	fclose(stream);

	auto* handle = reinterpret_cast<PT_HANDLE*>(vals);
	if (result != OKAY)
		valsFreeUp(&handle);
	else
		*hpp_vals = handle;
	return result;
}

/*
 * FUNCTION: valsCheckFileType()
 * DESCRIPTION:
 *   Checks if the passed file is the proper type of effect file.
 */
int PT_DECLSPEC valsCheckFileType(wchar_t *wcp_file_path, int *ip_proper_type, CSlout *hp_slout)
{
	FILE *stream;
	wchar_t wcp_line_str[PT_MAX_GENERIC_STRLEN];
	wchar_t wcp_type_str[PT_MAX_GENERIC_STRLEN];
	int exists;

	*ip_proper_type = IS_FALSE;

	if (wcp_file_path == NULL)
		return(NOT_OKAY);
                          
    /* Make sure the file exists */
    if (fileExist_Wide(wcp_file_path, &exists) != OKAY)
       return(NOT_OKAY);
    if (!exists)
       return(OKAY);                     
                          
	/* Open the file for reading */
	stream = fileOpen_Wide(wcp_file_path, L"r", hp_slout);
	if (stream == NULL)
		return(OKAY);

	/* Get the Effect Type */
	fgetws(wcp_line_str, LINE_LENGTH, stream);

	if (wcslen(wcp_line_str) <= 0)
	{
		fclose(stream);
		return(OKAY);
	}

	swscanf(wcp_line_str, L"%s\n", wcp_type_str);

	if (wcslen(wcp_type_str) <= 0)
	{
		fclose(stream);
		return(OKAY);
	}

	if (!(wcscmp(wcp_type_str, L"CLASS1")))
	{
		*ip_proper_type = IS_TRUE;
		fclose(stream);
	}

	fclose(stream);

	return(OKAY);
}
