#include <akriti/ai/secrets.hpp>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincred.h>
#else
#include <map>
#include <mutex>
#endif

namespace ak::ai {

void wipe(std::string& s) {
  volatile char* p = s.data();
  for (std::size_t i = 0; i < s.size(); ++i) p[i] = 0;
  s.clear();
}

bool hasSecret(const std::string& name) {
  std::string s = loadSecret(name);
  bool has = !s.empty();
  wipe(s);
  return has;
}

#if defined(_WIN32)

namespace {
std::wstring target(const std::string& name) {
  std::string s = "Akriti/" + name;
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(std::size_t(n), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
}  // namespace

bool secretStoreLasts() { return true; }

bool saveSecret(const std::string& name, const std::string& value) {
  std::wstring t = target(name), user = L"Akriti";
  CREDENTIALW c{};
  c.Type = CRED_TYPE_GENERIC;
  c.TargetName = t.data();
  c.UserName = user.data();
  c.CredentialBlobSize = DWORD(value.size());
  c.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(value.data()));
  c.Persist = CRED_PERSIST_LOCAL_MACHINE;  // this user on this computer; not carried to others
  return CredWriteW(&c, 0) != 0;
}

std::string loadSecret(const std::string& name) {
  PCREDENTIALW c = nullptr;
  if (!CredReadW(target(name).c_str(), CRED_TYPE_GENERIC, 0, &c)) return {};
  std::string s(reinterpret_cast<const char*>(c->CredentialBlob), c->CredentialBlobSize);
  SecureZeroMemory(c->CredentialBlob, c->CredentialBlobSize);
  CredFree(c);
  return s;
}

void forgetSecret(const std::string& name) { CredDeleteW(target(name).c_str(), CRED_TYPE_GENERIC, 0); }

#else

namespace {
std::mutex m;
std::map<std::string, std::string>& kept() {
  static std::map<std::string, std::string> k;
  return k;
}
}  // namespace

bool secretStoreLasts() { return false; }
bool saveSecret(const std::string& name, const std::string& value) {
  std::lock_guard g(m);
  kept()[name] = value;
  return true;
}
std::string loadSecret(const std::string& name) {
  std::lock_guard g(m);
  auto i = kept().find(name);
  return i == kept().end() ? std::string() : i->second;
}
void forgetSecret(const std::string& name) {
  std::lock_guard g(m);
  if (auto i = kept().find(name); i != kept().end()) wipe(i->second), kept().erase(i);
}

#endif

}  // namespace ak::ai
