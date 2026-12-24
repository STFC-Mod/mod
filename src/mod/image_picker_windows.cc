// PickImageFile on Windows.
#if _WIN32
#include "image_picker.h"

#include "file.h"

#include <Windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <filesystem>
#include <stdexcept>
#include <thread>
#include <utility>

namespace
{
void CheckDialog(HRESULT result)
{
  if (FAILED(result))
    throw std::runtime_error("the file dialog could not be opened");
}

std::string ShowImageDialog(const std::string& title)
{
  struct Apartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~Apartment()
    {
      if (SUCCEEDED(result))
        CoUninitialize();
    }
  } apartment;
  CheckDialog(apartment.result);
  Microsoft::WRL::ComPtr<IFileOpenDialog> dialog;
  CheckDialog(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)));
  DWORD options = 0;
  CheckDialog(dialog->GetOptions(&options));
  // The game finds its files from the current folder, which the dialog would otherwise change.
  CheckDialog(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR));
  const COMDLG_FILTERSPEC images{L"PNG, JPEG (*.png; *.jpg; *.jpeg)", L"*.png;*.jpg;*.jpeg"};
  CheckDialog(dialog->SetFileTypes(1, &images));
  CheckDialog(dialog->SetTitle(File::FromUtf8(title).c_str()));
  // Without an owner: the dialog would otherwise disable the game's window.
  const auto shown = dialog->Show(nullptr);
  if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED))
    return {};
  CheckDialog(shown);
  Microsoft::WRL::ComPtr<IShellItem> item;
  CheckDialog(dialog->GetResult(&item));
  PWSTR raw = nullptr;
  CheckDialog(item->GetDisplayName(SIGDN_FILESYSPATH, &raw));
  const std::filesystem::path path(raw);
  CoTaskMemFree(raw);
  const auto utf8 = path.u8string();
  return {reinterpret_cast<const char*>(utf8.data()), utf8.size()};
}
} // namespace

std::future<std::string> PickImageFile(std::string title)
{
  std::packaged_task<std::string()> task([title = std::move(title)] { return ShowImageDialog(title); });
  auto                              result = task.get_future();
  std::thread(std::move(task)).detach();
  return result;
}
#endif
