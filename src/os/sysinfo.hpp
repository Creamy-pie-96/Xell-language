#pragma once

// =============================================================================
// sysinfo.hpp — portable system information (processes, memory, CPU, uptime).
//
// One API, three implementations (Linux /proc, macOS sysctl/libproc/mach,
// Windows Toolhelp/psapi). Builtins use only this, so ps(), free(), uptime()
// and friends return the same shape of data on every OS.
// =============================================================================

#include <cstdint>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <libproc.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <ctime>
#else
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/sysinfo.h>
#include <unistd.h>
#endif
#ifndef _WIN32
#include <sys/utsname.h>
#endif

namespace xell
{
    namespace os
    {
        struct ProcInfo
        {
            int64_t pid = 0;
            int64_t ppid = 0;
            std::string name;    // short executable name
            std::string cmdline; // full command line when available, else name
            int64_t rssBytes = 0;
        };

        struct MemInfo
        {
            int64_t total = 0;
            int64_t available = 0; // what a new program could use
            int64_t free = 0;      // completely unused
            int64_t buffers = 0;
            int64_t cached = 0;
            int64_t swapTotal = 0;
            int64_t swapFree = 0;
        };

        // Cumulative CPU time counters (any unit; only differences matter).
        struct CpuTimes
        {
            uint64_t idle = 0;
            uint64_t total = 0;
        };

#if defined(_WIN32)
        inline std::string narrowW(const wchar_t *w)
        {
            if (!w || !*w)
                return {};
            int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
            std::string s(n > 0 ? n - 1 : 0, '\0');
            if (n > 1)
                WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
            return s;
        }

        inline std::vector<ProcInfo> listProcesses()
        {
            std::vector<ProcInfo> out;
            HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            if (snap == INVALID_HANDLE_VALUE)
                return out;
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe))
            {
                do
                {
                    ProcInfo p;
                    p.pid = pe.th32ProcessID;
                    p.ppid = pe.th32ParentProcessID;
                    p.name = narrowW(pe.szExeFile);
                    p.cmdline = p.name;
                    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                    if (h)
                    {
                        PROCESS_MEMORY_COUNTERS pmc{};
                        if (GetProcessMemoryInfo(h, &pmc, sizeof(pmc)))
                            p.rssBytes = static_cast<int64_t>(pmc.WorkingSetSize);
                        wchar_t path[MAX_PATH * 2];
                        DWORD len = MAX_PATH * 2;
                        if (QueryFullProcessImageNameW(h, 0, path, &len))
                            p.cmdline = narrowW(path);
                        CloseHandle(h);
                    }
                    out.push_back(std::move(p));
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
            return out;
        }

        inline MemInfo memory()
        {
            MemInfo m;
            MEMORYSTATUSEX ms{};
            ms.dwLength = sizeof(ms);
            if (GlobalMemoryStatusEx(&ms))
            {
                m.total = static_cast<int64_t>(ms.ullTotalPhys);
                m.available = static_cast<int64_t>(ms.ullAvailPhys);
                m.free = m.available;
                // Page file minus RAM approximates swap.
                int64_t pf = static_cast<int64_t>(ms.ullTotalPageFile) - m.total;
                int64_t pfFree = static_cast<int64_t>(ms.ullAvailPageFile) - m.available;
                m.swapTotal = pf > 0 ? pf : 0;
                m.swapFree = pfFree > 0 ? pfFree : 0;
            }
            PERFORMANCE_INFORMATION pi{};
            if (GetPerformanceInfo(&pi, sizeof(pi)))
                m.cached = static_cast<int64_t>(pi.SystemCache) * static_cast<int64_t>(pi.PageSize);
            return m;
        }

        inline CpuTimes cpuTimes()
        {
            FILETIME idle, kernel, user;
            CpuTimes c;
            if (GetSystemTimes(&idle, &kernel, &user))
            {
                auto u64 = [](const FILETIME &f)
                { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
                c.idle = u64(idle);
                c.total = u64(kernel) + u64(user); // kernel time includes idle
            }
            return c;
        }

        inline int64_t uptimeSeconds() { return static_cast<int64_t>(GetTickCount64() / 1000); }

        inline int cpuCount()
        {
            SYSTEM_INFO si;
            GetNativeSystemInfo(&si);
            return static_cast<int>(si.dwNumberOfProcessors);
        }

        inline bool loadAverage(double out[3])
        {
            out[0] = out[1] = out[2] = 0.0; // Windows has no load average
            return false;
        }

#elif defined(__APPLE__)
        inline std::vector<ProcInfo> listProcesses()
        {
            std::vector<ProcInfo> out;
            int n = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
            if (n <= 0)
                return out;
            std::vector<pid_t> pids(static_cast<size_t>(n) / sizeof(pid_t) + 16);
            n = proc_listpids(PROC_ALL_PIDS, 0, pids.data(), static_cast<int>(pids.size() * sizeof(pid_t)));
            int count = n / static_cast<int>(sizeof(pid_t));
            for (int i = 0; i < count; ++i)
            {
                pid_t pid = pids[static_cast<size_t>(i)];
                if (pid <= 0)
                    continue;
                ProcInfo p;
                p.pid = pid;
                struct proc_bsdinfo bi{};
                if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &bi, sizeof(bi)) == sizeof(bi))
                {
                    p.ppid = bi.pbi_ppid;
                    p.name = bi.pbi_name[0] ? bi.pbi_name : bi.pbi_comm;
                }
                else
                {
                    char nm[2 * MAXCOMLEN + 1] = {0};
                    if (proc_name(pid, nm, sizeof(nm)) <= 0)
                        continue; // gone or not visible
                    p.name = nm;
                }
                struct proc_taskinfo ti{};
                if (proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &ti, sizeof(ti)) == sizeof(ti))
                    p.rssBytes = static_cast<int64_t>(ti.pti_resident_size);
                char path[PROC_PIDPATHINFO_MAXSIZE] = {0};
                p.cmdline = proc_pidpath(pid, path, sizeof(path)) > 0 ? std::string(path) : p.name;
                out.push_back(std::move(p));
            }
            return out;
        }

        inline MemInfo memory()
        {
            MemInfo m;
            int64_t memsize = 0;
            size_t len = sizeof(memsize);
            if (sysctlbyname("hw.memsize", &memsize, &len, nullptr, 0) == 0)
                m.total = memsize;
            vm_statistics64_data_t vs{};
            mach_msg_type_number_t cnt = HOST_VM_INFO64_COUNT;
            vm_size_t page = 0;
            host_page_size(mach_host_self(), &page);
            if (host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vs), &cnt) == KERN_SUCCESS)
            {
                int64_t pg = static_cast<int64_t>(page);
                m.free = static_cast<int64_t>(vs.free_count) * pg;
                m.cached = static_cast<int64_t>(vs.external_page_count) * pg;
                m.available = (static_cast<int64_t>(vs.free_count) + vs.inactive_count + vs.purgeable_count) * pg;
            }
            struct xsw_usage sw{};
            len = sizeof(sw);
            if (sysctlbyname("vm.swapusage", &sw, &len, nullptr, 0) == 0)
            {
                m.swapTotal = static_cast<int64_t>(sw.xsu_total);
                m.swapFree = static_cast<int64_t>(sw.xsu_avail);
            }
            return m;
        }

        inline CpuTimes cpuTimes()
        {
            CpuTimes c;
            host_cpu_load_info_data_t li{};
            mach_msg_type_number_t cnt = HOST_CPU_LOAD_INFO_COUNT;
            if (host_statistics(mach_host_self(), HOST_CPU_LOAD_INFO, reinterpret_cast<host_info_t>(&li), &cnt) == KERN_SUCCESS)
            {
                for (int i = 0; i < CPU_STATE_MAX; ++i)
                    c.total += li.cpu_ticks[i];
                c.idle = li.cpu_ticks[CPU_STATE_IDLE];
            }
            return c;
        }

        inline int64_t uptimeSeconds()
        {
            struct timeval boot{};
            size_t len = sizeof(boot);
            int mib[2] = {CTL_KERN, KERN_BOOTTIME};
            if (sysctl(mib, 2, &boot, &len, nullptr, 0) == 0 && boot.tv_sec > 0)
                return static_cast<int64_t>(time(nullptr) - boot.tv_sec);
            return 0;
        }

        inline int cpuCount()
        {
            long n = sysconf(_SC_NPROCESSORS_ONLN);
            return n > 0 ? static_cast<int>(n) : 1;
        }

        inline bool loadAverage(double out[3])
        {
            out[0] = out[1] = out[2] = 0.0;
            return ::getloadavg(out, 3) == 3;
        }

#else // Linux
        inline std::vector<ProcInfo> listProcesses()
        {
            std::vector<ProcInfo> out;
            std::error_code ec;
            for (auto &entry : std::filesystem::directory_iterator(
                     "/proc", std::filesystem::directory_options::skip_permission_denied, ec))
            {
                std::string name = entry.path().filename().string();
                if (name.empty() || !std::all_of(name.begin(), name.end(), [](unsigned char c)
                                                 { return std::isdigit(c) != 0; }))
                    continue;
                ProcInfo p;
                p.pid = std::stoll(name);
                std::ifstream cfs("/proc/" + name + "/comm");
                if (!cfs || !std::getline(cfs, p.name))
                    continue; // exited meanwhile
                std::ifstream sfs("/proc/" + name + "/status");
                std::string sl;
                while (std::getline(sfs, sl))
                {
                    if (sl.compare(0, 5, "PPid:") == 0)
                        p.ppid = std::stoll(sl.substr(5));
                    else if (sl.compare(0, 6, "VmRSS:") == 0)
                    {
                        std::istringstream iss(sl.substr(6));
                        iss >> p.rssBytes;
                        p.rssBytes *= 1024;
                    }
                }
                std::ifstream cmd("/proc/" + name + "/cmdline", std::ios::binary);
                std::string raw((std::istreambuf_iterator<char>(cmd)), std::istreambuf_iterator<char>());
                while (!raw.empty() && raw.back() == '\0')
                    raw.pop_back();
                std::replace(raw.begin(), raw.end(), '\0', ' ');
                p.cmdline = raw.empty() ? p.name : raw;
                out.push_back(std::move(p));
            }
            return out;
        }

        inline MemInfo memory()
        {
            MemInfo m;
            std::ifstream ifs("/proc/meminfo");
            std::string key, unit, sl;
            while (std::getline(ifs, sl))
            {
                std::istringstream iss(sl);
                int64_t val = 0;
                iss >> key >> val >> unit;
                val *= 1024;
                if (key == "MemTotal:")
                    m.total = val;
                else if (key == "MemFree:")
                    m.free = val;
                else if (key == "MemAvailable:")
                    m.available = val;
                else if (key == "Buffers:")
                    m.buffers = val;
                else if (key == "Cached:")
                    m.cached = val;
                else if (key == "SwapTotal:")
                    m.swapTotal = val;
                else if (key == "SwapFree:")
                    m.swapFree = val;
            }
            if (m.total == 0)
            {
                struct sysinfo si{};
                if (::sysinfo(&si) == 0)
                {
                    m.total = static_cast<int64_t>(si.totalram) * si.mem_unit;
                    m.free = static_cast<int64_t>(si.freeram) * si.mem_unit;
                    m.swapTotal = static_cast<int64_t>(si.totalswap) * si.mem_unit;
                    m.swapFree = static_cast<int64_t>(si.freeswap) * si.mem_unit;
                }
            }
            if (m.available == 0)
                m.available = m.free;
            return m;
        }

        inline CpuTimes cpuTimes()
        {
            CpuTimes c;
            std::ifstream ifs("/proc/stat");
            std::string cpu;
            ifs >> cpu;
            uint64_t v = 0;
            for (int i = 0; ifs >> v; ++i)
            {
                c.total += v;
                if (i == 3 || i == 4) // idle + iowait
                    c.idle += v;
                if (ifs.peek() == '\n')
                    break;
            }
            return c;
        }

        inline int64_t uptimeSeconds()
        {
            struct sysinfo si{};
            return ::sysinfo(&si) == 0 ? static_cast<int64_t>(si.uptime) : 0;
        }

        inline int cpuCount()
        {
            long n = sysconf(_SC_NPROCESSORS_ONLN);
            return n > 0 ? static_cast<int>(n) : 1;
        }

        inline bool loadAverage(double out[3])
        {
            out[0] = out[1] = out[2] = 0.0;
            return ::getloadavg(out, 3) == 3;
        }
#endif

        inline int64_t currentPid()
        {
#if defined(_WIN32)
            return static_cast<int64_t>(GetCurrentProcessId());
#else
            return static_cast<int64_t>(::getpid());
#endif
        }

        // Parent of the current process (0 if unknown).
        inline int64_t parentPid()
        {
#if defined(_WIN32)
            const int64_t self = static_cast<int64_t>(GetCurrentProcessId());
            for (const auto &p : listProcesses())
                if (p.pid == self)
                    return p.ppid;
            return 0;
#else
            return static_cast<int64_t>(::getppid());
#endif
        }

        // This machine's host name ("" if unknown).
        inline std::string hostName()
        {
#if defined(_WIN32)
            wchar_t buf[256];
            DWORD n = 256;
            if (!GetComputerNameExW(ComputerNameDnsHostname, buf, &n))
                return {};
            return narrowW(buf);
#else
            char buf[256] = {};
            if (::gethostname(buf, sizeof(buf) - 1) != 0)
                return {};
            return buf;
#endif
        }

        // OS kernel version: uname -r on POSIX, "major.minor.build" on Windows.
        inline std::string kernelRelease()
        {
#if defined(_WIN32)
            // RtlGetVersion is not affected by the manifest-based version lie.
            using RtlGetVersionFn = LONG(WINAPI *)(OSVERSIONINFOW *);
            HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
            auto fn = ntdll ? reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
            OSVERSIONINFOW v{};
            v.dwOSVersionInfoSize = sizeof(v);
            if (!fn || fn(&v) != 0)
                return {};
            return std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." +
                   std::to_string(v.dwBuildNumber);
#else
            struct utsname u;
            return ::uname(&u) == 0 ? std::string(u.release) : std::string();
#endif
        }

        // CPU usage in percent over the given interval.
        inline double cpuUsagePercent(int sampleMs = 100);
    } // namespace os
} // namespace xell

#include <chrono>
#include <thread>

inline double xell::os::cpuUsagePercent(int sampleMs)
{
    CpuTimes a = cpuTimes();
    std::this_thread::sleep_for(std::chrono::milliseconds(sampleMs));
    CpuTimes b = cpuTimes();
    if (b.total <= a.total)
        return 0.0;
    double total = static_cast<double>(b.total - a.total);
    double idle = static_cast<double>(b.idle - a.idle);
    double pct = 100.0 * (1.0 - idle / total);
    return pct < 0.0 ? 0.0 : (pct > 100.0 ? 100.0 : pct);
}
