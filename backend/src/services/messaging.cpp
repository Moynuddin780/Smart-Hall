#include "services/messaging.hpp"

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#include "core/config.hpp"
#include "core/datetime.hpp"
#include "core/strings.hpp"

namespace messaging {

namespace {
std::string env(const char* k) {
    const char* v = std::getenv(k);
    return v ? std::string(v) : std::string();
}

bool testing_outbox(const std::string& line) {
    if (!core::config().testing) return false;
    std::ofstream(core::config().instance_dir + "/outbox.log", std::ios::app) << line << "\n";
    return true;
}

// runs curl with an argument vector (no shell), stdin from `input`; true on exit code 0
bool run_curl(const std::vector<std::string>& args, const std::string& input = "") {
    auto tmp = std::filesystem::temp_directory_path() / ("sh_msg_" + core::random_token(12));
    { std::ofstream(tmp, std::ios::binary) << input; }
    pid_t pid = fork();
    if (pid == 0) {
        FILE* in = std::freopen(tmp.c_str(), "rb", stdin);
        (void)in;
        std::freopen("/dev/null", "wb", stdout);
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>("curl"));
        for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp("curl", argv.data());
        _exit(127);
    }
    int st = 0;
    bool ok = pid > 0 && waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    return ok;
}

std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char ch : s) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') o += static_cast<char>(ch);
        else { o += '%'; o += hex[ch >> 4]; o += hex[ch & 15]; }
    }
    return o;
}

std::string replace_all(std::string s, const std::string& a, const std::string& b) {
    for (size_t p = s.find(a); p != std::string::npos; p = s.find(a, p + b.size())) s.replace(p, a.size(), b);
    return s;
}
}  // namespace

bool email_enabled() {
    return core::config().testing ||
           (!env("SMTP_URL").empty() && !env("SMTP_FROM").empty() && (env("SMTP_USER").empty() || !env("SMTP_PASSWORD").empty()));
}
bool sms_enabled() { return core::config().testing || env("SMS_API_URL").find("{to}") != std::string::npos; }

bool send_email(const std::string& to, const std::string& subject, const std::string& body) {
    if (to.find_first_of("\r\n<>") != std::string::npos) return false;
    if (testing_outbox("email " + to + " | " + subject + " | " + body)) return true;
    if (!email_enabled()) return false;
    std::string from = env("SMTP_FROM");
    std::string msg = "From: Smart Hall <" + from + ">\r\nTo: <" + to + ">\r\nSubject: " + subject +
                      "\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n" + body + "\r\n";
    std::vector<std::string> a = {"-sS", "--max-time", "20", "--ssl-reqd", "--url", env("SMTP_URL"), "--mail-from", from, "--mail-rcpt", to, "-T", "-"};
    // the login goes in a private netrc file, never on the command line (the container shares the host's process list)
    std::filesystem::path netrc;
    if (!env("SMTP_USER").empty()) {
        std::string url = env("SMTP_URL"), host = url.substr(url.find("://") == std::string::npos ? 0 : url.find("://") + 3);
        host = host.substr(0, host.find_first_of(":/"));
        auto quote = [](const std::string& v) {
            std::string o = "\"";
            for (char ch : v) { if (ch == '"' || ch == '\\') o += '\\'; o += ch; }
            return o + "\"";
        };
        netrc = std::filesystem::temp_directory_path() / ("sh_nrc_" + core::random_token(12));
        int fd = ::open(netrc.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
        if (fd < 0) return false;
        std::string line = "machine " + host + " login " + quote(env("SMTP_USER")) + " password " + quote(env("SMTP_PASSWORD")) + "\n";
        bool wrote = ::write(fd, line.data(), line.size()) == static_cast<ssize_t>(line.size());
        ::close(fd);
        if (!wrote) { std::error_code ec; std::filesystem::remove(netrc, ec); return false; }
        a.push_back("--netrc-file");
        a.push_back(netrc.string());
    }
    bool ok = run_curl(a, msg);
    if (!netrc.empty()) { std::error_code ec; std::filesystem::remove(netrc, ec); }
    if (!ok) std::cerr << "[messaging] e-mail to " << to << " failed" << std::endl;
    return ok;
}

bool send_sms(const std::string& to, const std::string& text) {
    if (testing_outbox("sms " + to + " | " + text)) return true;
    if (!sms_enabled()) return false;
    std::string url = replace_all(replace_all(env("SMS_API_URL"), "{to}", url_encode(to)), "{text}", url_encode(text));
    bool ok = run_curl({"-sS", "-f", "--max-time", "20", url});
    if (!ok) std::cerr << "[messaging] SMS to " << to << " failed" << std::endl;
    return ok;
}

}  // namespace messaging
