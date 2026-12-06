#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

// Ini file through the Win32 profile API, which keeps comments and layout when writing. Section, key and value
// strings are UTF-8.
class IniFile
{
public:
	IniFile() = default;
	explicit IniFile(std::filesystem::path path);

	bool GetBool(const char* section, const char* key, bool defaultValue) const;
	int32_t GetInt(const char* section, const char* key, int32_t defaultValue) const;
	float GetFloat(const char* section, const char* key, float defaultValue) const;
	std::string GetString(const char* section, const char* key, const char* defaultValue) const;

	void SetBool(const char* section, const char* key, bool value) const;
	void SetInt(const char* section, const char* key, int32_t value) const;
	void SetFloat(const char* section, const char* key, float value) const;
	void SetString(const char* section, const char* key, const char* value) const;

private:
	// Reads the raw value, writes defaultValue to the file and returns false if the key doesn't exist
	bool Read(const char* section, const char* key, const std::string& defaultValue, std::string& value) const;

	std::filesystem::path Path;
};
