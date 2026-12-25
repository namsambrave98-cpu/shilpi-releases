#include "file_dialog.hpp"

#include <cstdio>
#include <cstring>
#include <cstdlib>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#endif

namespace ak::app {

#if defined(_WIN32)

namespace {
std::wstring widen(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n - 1, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
  return w;
}
std::string narrow(const wchar_t* w) {
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  return s;
}
std::wstring filterString(const std::vector<FileFilter>& filters) {
  std::wstring f;
  for (auto& flt : filters) {
    std::wstring pat;
    for (auto& e : flt.extensions) pat += (pat.empty() ? L"*." : L";*.") + widen(e);
    f += widen(flt.name) + L" (" + pat + L")" + L'\0' + pat + L'\0';
  }
  f += L"All files (*.*)";
  f += L'\0';
  f += L"*.*";
  f += L'\0';
  return f;
}
}  // namespace

bool nativeDialogsAvailable() { return true; }

std::string openFileDialog(const std::string& title, const std::vector<FileFilter>& filters) {
  wchar_t buf[4096] = L"";
  std::wstring flt = filterString(filters), t = widen(title);
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof ofn;
  ofn.lpstrFilter = flt.c_str();
  ofn.lpstrFile = buf;
  ofn.nMaxFile = 4096;
  ofn.lpstrTitle = t.c_str();
  ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  return GetOpenFileNameW(&ofn) ? narrow(buf) : std::string();
}

std::string saveFileDialog(const std::string& title, const std::vector<FileFilter>& filters, const std::string& def) {
  wchar_t buf[4096] = L"";
  std::wstring d = widen(def);
  wcsncpy_s(buf, d.c_str(), _TRUNCATE);
  std::wstring flt = filterString(filters), t = widen(title);
  std::wstring ext = filters.empty() || filters[0].extensions.empty() ? L"" : widen(filters[0].extensions[0]);
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof ofn;
  ofn.lpstrFilter = flt.c_str();
  ofn.lpstrFile = buf;
  ofn.nMaxFile = 4096;
  ofn.lpstrTitle = t.c_str();
  ofn.lpstrDefExt = ext.c_str();
  ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  return GetSaveFileNameW(&ofn) ? narrow(buf) : std::string();
}

std::string folderDialog(const std::string& title) {
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  std::string out;
  IFileOpenDialog* d = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
    DWORD o = 0;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
    d->SetTitle(widen(title).c_str());
    IShellItem* item = nullptr;
    wchar_t* path = nullptr;
    if (SUCCEEDED(d->Show(GetActiveWindow())) && SUCCEEDED(d->GetResult(&item))) {
      if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) out = narrow(path), CoTaskMemFree(path);
      item->Release();
    }
    d->Release();
  }
  if (SUCCEEDED(com)) CoUninitialize();
  return out;
}

#else  // Linux and macOS: ask a helper program

namespace {
std::string quote(const std::string& s) {
  std::string q = "'";
  for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
  return q + "'";
}

std::string runCapture(const std::string& cmd) {
  FILE* p = popen(cmd.c_str(), "r");
  if (!p) return {};
  std::string out;
  char buf[1024];
  while (std::fgets(buf, sizeof buf, p)) out += buf;
  pclose(p);
  while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
  return out;
}

bool have(const char* prog) {
  std::string c = std::string("command -v ") + prog + " >/dev/null 2>&1";
  return std::system(c.c_str()) == 0;
}
}  // namespace

bool nativeDialogsAvailable() {
#if defined(__APPLE__)
  return true;
#else
  return have("zenity") || have("kdialog");
#endif
}

std::string folderDialog(const std::string& title) {
#if defined(__APPLE__)
  return runCapture("osascript -e " + quote("POSIX path of (choose folder with prompt \"" + title + "\")") + " 2>/dev/null");
#else
  if (have("zenity")) return runCapture("zenity --file-selection --directory --title=" + quote(title) + " 2>/dev/null");
  if (have("kdialog")) return runCapture("kdialog --title " + quote(title) + " --getexistingdirectory . 2>/dev/null");
  return {};
#endif
}

static std::string dialog(bool save, const std::string& title, const std::vector<FileFilter>& filters, const std::string& def) {
#if defined(__APPLE__)
  std::string script = save ? "POSIX path of (choose file name with prompt \"" + title + "\" default name \"" + def + "\")"
                            : "POSIX path of (choose file with prompt \"" + title + "\")";
  return runCapture("osascript -e " + quote(script) + " 2>/dev/null");
#else
  if (have("zenity")) {
    std::string cmd = "zenity --file-selection --title=" + quote(title);
    if (save) cmd += " --save --confirm-overwrite --filename=" + quote(def);
    for (auto& f : filters) {
      std::string pats;
      for (auto& e : f.extensions) pats += " *." + e;
      cmd += " --file-filter=" + quote(f.name + " |" + pats);
    }
    return runCapture(cmd + " 2>/dev/null");
  }
  if (have("kdialog")) {
    std::string pats;
    for (auto& f : filters)
      for (auto& e : f.extensions) pats += "*." + e + " ";
    return runCapture(std::string("kdialog --title ") + quote(title) + (save ? " --getsavefilename " : " --getopenfilename ") +
                      quote(save ? def : ".") + " " + quote(pats) + " 2>/dev/null");
  }
  return {};
#endif
}

std::string openFileDialog(const std::string& title, const std::vector<FileFilter>& filters) {
  return dialog(false, title, filters, "");
}
std::string saveFileDialog(const std::string& title, const std::vector<FileFilter>& filters, const std::string& def) {
  return dialog(true, title, filters, def);
}

#endif

std::string copyPicture(const std::vector<std::uint8_t>& px, int pw, int ph) {
#ifdef _WIN32
  const std::size_t row = std::size_t(pw) * 4;
  if (px.size() < row * std::size_t(ph)) return "Could not make the picture";
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + row * std::size_t(ph));
  if (!mem) return "There is not enough memory for the picture";
  auto* to = static_cast<std::uint8_t*>(GlobalLock(mem));
  BITMAPINFOHEADER bi{};
  bi.biSize = sizeof bi, bi.biWidth = pw, bi.biHeight = ph, bi.biPlanes = 1, bi.biBitCount = 32, bi.biCompression = BI_RGB;
  std::memcpy(to, &bi, sizeof bi);
  to += sizeof bi;
  for (int y = 0; y < ph; ++y)
    for (int x = 0; x < pw; ++x) {
      const std::uint8_t* s = &px[(std::size_t(ph - 1 - y) * std::size_t(pw) + std::size_t(x)) * 4];
      std::uint8_t* d = to + (std::size_t(y) * std::size_t(pw) + std::size_t(x)) * 4;
      d[0] = s[2], d[1] = s[1], d[2] = s[0], d[3] = 255;
    }
  GlobalUnlock(mem);
  if (!OpenClipboard(nullptr)) {
    GlobalFree(mem);
    return "Another program holds the clipboard; try again";
  }
  EmptyClipboard();
  const bool ok = SetClipboardData(CF_DIB, mem) != nullptr;
  CloseClipboard();
  return ok ? "" : "The clipboard did not take the picture";
#else
  (void)px, (void)pw, (void)ph;
  return "Pictures go to the clipboard on Windows; ViewCaptureToFile saves one here";
#endif
}

}  // namespace ak::app
