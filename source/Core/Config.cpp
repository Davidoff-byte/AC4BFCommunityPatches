#include "Config.h"
#include <Windows.h>
#include <cstdlib>

namespace
{
	std::wstring Widen(const char* text)
	{
		int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
		std::wstring result(length > 0 ? length - 1 : 0, L'\0');
		MultiByteToWideChar(CP_UTF8, 0, text, -1, result.data(), length);

		return result;
	}

	std::string Narrow(const wchar_t* text)
	{
		int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
		std::string result(length > 0 ? length - 1 : 0, '\0');
		WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);

		return result;
	}

	// Never a real value, tells a missing key apart from an empty one
	constexpr wchar_t MissingValue[] = L"\x1F<missing>\x1F";
}

IniFile::IniFile(std::filesystem::path path)
	: Path(std::move(path))
{
}

bool IniFile::Read(const char* section, const char* key, const std::string& defaultValue, std::string& value) const
{
	wchar_t buffer[1024];
	GetPrivateProfileStringW(Widen(section).c_str(), Widen(key).c_str(), MissingValue, buffer, _countof(buffer), Path.c_str());

	if (wcscmp(buffer, MissingValue) == 0)
	{
		SetString(section, key, defaultValue.c_str());
		value = defaultValue;

		return false;
	}

	value = Narrow(buffer);

	return true;
}

bool IniFile::GetBool(const char* section, const char* key, bool defaultValue) const
{
	std::string value;

	if (!Read(section, key, defaultValue ? "True" : "False", value))
	{
		return defaultValue;
	}

	if (_stricmp(value.c_str(), "true") == 0 || _stricmp(value.c_str(), "yes") == 0 || _stricmp(value.c_str(), "on") == 0 || value == "1")
	{
		return true;
	}

	if (_stricmp(value.c_str(), "false") == 0 || _stricmp(value.c_str(), "no") == 0 || _stricmp(value.c_str(), "off") == 0 || value == "0")
	{
		return false;
	}

	return defaultValue;
}

int32_t IniFile::GetInt(const char* section, const char* key, int32_t defaultValue) const
{
	std::string value;

	if (!Read(section, key, std::to_string(defaultValue), value))
	{
		return defaultValue;
	}

	char* end = nullptr;
	long result = strtol(value.c_str(), &end, 0);

	return end != value.c_str() ? (int32_t)result : defaultValue;
}

float IniFile::GetFloat(const char* section, const char* key, float defaultValue) const
{
	char text[64];
	snprintf(text, sizeof(text), "%g", defaultValue);

	std::string value;

	if (!Read(section, key, text, value))
	{
		return defaultValue;
	}

	char* end = nullptr;
	float result = strtof(value.c_str(), &end);

	return end != value.c_str() ? result : defaultValue;
}

std::string IniFile::GetString(const char* section, const char* key, const char* defaultValue) const
{
	std::string value;
	Read(section, key, defaultValue, value);

	return value;
}

void IniFile::SetBool(const char* section, const char* key, bool value) const
{
	SetString(section, key, value ? "True" : "False");
}

void IniFile::SetInt(const char* section, const char* key, int32_t value) const
{
	SetString(section, key, std::to_string(value).c_str());
}

void IniFile::SetFloat(const char* section, const char* key, float value) const
{
	char text[64];
	snprintf(text, sizeof(text), "%g", value);

	SetString(section, key, text);
}

void IniFile::SetString(const char* section, const char* key, const char* value) const
{
	WritePrivateProfileStringW(Widen(section).c_str(), Widen(key).c_str(), Widen(value).c_str(), Path.c_str());
}
