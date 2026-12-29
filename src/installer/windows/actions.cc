// Custom actions of the Windows installer: find the game's folder and check that it holds the game. Windows Installer
// has no action of its own that can read the official launcher's settings file or check a folder the player picks.
#include <windows.h>

#include <msi.h>
#include <msiquery.h>

#include <algorithm>
#include <string>

namespace
{
constexpr wchar_t kUsualFolder[] = L"C:\\Games\\Star Trek Fleet Command\\Star Trek Fleet Command\\default\\game\\";

std::wstring GetProperty(MSIHANDLE install, const wchar_t* name)
{
  wchar_t empty[] = L"";
  DWORD   length  = 0;
  if (MsiGetPropertyW(install, name, empty, &length) != ERROR_MORE_DATA)
    return {};
  std::wstring value(++length, L'\0');
  if (MsiGetPropertyW(install, name, value.data(), &length) != ERROR_SUCCESS)
    return {};
  value.resize(length);
  return value;
}

bool HasGame(std::wstring folder)
{
  if (folder.empty())
    return false;
  if (folder.back() != L'\\')
    folder += L'\\';
  const auto attributes = GetFileAttributesW((folder + L"prime.exe").c_str());
  return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

// The official launcher keeps the game's folder in launcher_settings.ini, written with forward slashes.
std::wstring LauncherFolder()
{
  wchar_t    app_data[MAX_PATH];
  const auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", app_data, MAX_PATH);
  if (length == 0 || length >= MAX_PATH)
    return {};

  const auto settings = std::wstring(app_data) + L"\\Star Trek Fleet Command\\launcher_settings.ini";
  wchar_t    folder[1024];
  GetPrivateProfileStringW(L"General", L"152033..GAME_PATH", L"", folder, 1024, settings.c_str());
  std::wstring result = folder;
  std::ranges::replace(result, L'/', L'\\');
  return result;
}
} // namespace

// Sets INSTALLFOLDER, unless the command line did. Repair and uninstall keep to the folder the mod was installed in.
extern "C" __declspec(dllexport) UINT __stdcall FindGameFolder(MSIHANDLE install)
{
  if (!GetProperty(install, L"INSTALLFOLDER").empty())
    return ERROR_SUCCESS;

  auto folder = GetProperty(install, L"PREVIOUSFOLDER");
  if (folder.empty() || GetProperty(install, L"Installed").empty()) {
    if (const auto launcher = LauncherFolder(); HasGame(launcher))
      folder = launcher;
    else if (!HasGame(folder))
      folder = kUsualFolder;
  }
  return MsiSetPropertyW(install, L"INSTALLFOLDER", folder.c_str());
}

// Sets GAMEFOUND if INSTALLFOLDER holds the game, and clears it otherwise.
extern "C" __declspec(dllexport) UINT __stdcall CheckGameFolder(MSIHANDLE install)
{
  return MsiSetPropertyW(install, L"GAMEFOUND", HasGame(GetProperty(install, L"INSTALLFOLDER")) ? L"1" : L"");
}
