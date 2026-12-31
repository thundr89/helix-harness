#pragma once
#include "helix/llm_backend.hpp"
#include <filesystem>
#include <functional>
#include <sstream>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace helix {
// qwen4exp implements ModelAdapter::run only. Use its resident solo GEN protocol.
class Qwen4Process {
    struct Handle {
        HANDLE h = nullptr;
        ~Handle() { close(); }
        void close() {
            if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
            h = nullptr;
        }
    } process, job, input, output;
    std::string buffer;
    bool send(const std::string& data) {
        DWORD n = 0;
        return WriteFile(input.h, data.data(), DWORD(data.size()), &n, nullptr) && n == data.size();
    }
    template<class Tick>
    std::string line(ULONGLONG until, Tick tick) {
        while (GetTickCount64() < until) {
            tick();
            auto pos = buffer.find('\n');
            if (pos != buffer.npos) {
                auto s = buffer.substr(0,pos);
                buffer.erase(0,pos+1);
                if (!s.empty() && s.back()=='\r') s.pop_back();
                return s;
            }
            DWORD available=0, read=0;
            if (!PeekNamedPipe(output.h,nullptr,0,nullptr,&available,nullptr)) break;
            if (!available) {
                if (WaitForSingleObject(process.h,5)==WAIT_OBJECT_0) break;
                continue;
            }
            char bytes[8192];
            if (!ReadFile(output.h,bytes,std::min<DWORD>(sizeof(bytes),available),&read,nullptr)) break;
            buffer.append(bytes,read);
            if (buffer.size()>1024*1024) break;
        }
        stop();
        return "ERR Qwen4 engine timed out or closed its pipe. Reload the model.";
    }
public:
    bool active() const { return process.h != nullptr; }
    ~Qwen4Process() { stop(); }
    void stop() {
        if (active()) {
            if (input.h) send("QUIT\n");
            if (WaitForSingleObject(process.h,1500)==WAIT_TIMEOUT) TerminateProcess(process.h,1);
        }
        job.close(); process.close(); input.close(); output.close(); buffer.clear();
    }
    std::string start(const ModelConfig& cfg, const std::string& kv, int64_t& capacity) {
        namespace fs = std::filesystem;
        stop();
        wchar_t self[32768]{};
        if (!GetModuleFileNameW(nullptr,self,32768)) return "Cannot locate application";
        auto dir=fs::path(self).parent_path();
        auto exe=dir/L"basalt.exe";
        auto model=fs::absolute(fs::u8path(cfg.model_path));
        if (!fs::is_regular_file(exe) || model.native().find(L'"')!=std::wstring::npos ||
            kv.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789")!=std::string::npos)
            return "Missing adjacent basalt.exe or invalid model options";
        std::wstring cmd=L"\""+exe.native()+L"\" --serve --model \""+model.native()+L"\" --gpu "+
            std::to_wstring(cfg.gpu_device)+L" --max-context "+std::to_wstring(cfg.max_context)+
            L" --expert-profile qwen4exp-40x256.prof --kv "+std::wstring(kv.begin(),kv.end())+L" --spec "+std::to_wstring(cfg.spec)+
            L" --vram-reserve-mib "+std::to_wstring(cfg.vram_reserve_mib);
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        Handle reader,writer,err;
        err.h=CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr);
        if (!CreatePipe(&reader.h,&input.h,&sa,0) || !CreatePipe(&output.h,&writer.h,&sa,0) ||
            !SetHandleInformation(input.h,HANDLE_FLAG_INHERIT,0) ||
            !SetHandleInformation(output.h,HANDLE_FLAG_INHERIT,0)) return "Qwen4 pipe setup failed";
        job.h=CreateJobObjectW(nullptr,nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION policy{};
        policy.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job.h,JobObjectExtendedLimitInformation,&policy,sizeof(policy)))
            return "Qwen4 job setup failed";
        STARTUPINFOEXW si{}; si.StartupInfo.cb=sizeof(si);
        si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput=reader.h; si.StartupInfo.hStdOutput=writer.h; si.StartupInfo.hStdError=err.h;
        SIZE_T size=0;
        InitializeProcThreadAttributeList(nullptr,1,0,&size);
        std::vector<unsigned char> data(size);
        si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(data.data());
        if (!InitializeProcThreadAttributeList(si.lpAttributeList,1,0,&size)) return "Qwen4 handle setup";
        HANDLE inherit[]={reader.h,writer.h,err.h};
        PROCESS_INFORMATION pi{};
        bool ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                         inherit,sizeof(inherit),nullptr,nullptr) &&
            CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,
                CREATE_NO_WINDOW|CREATE_SUSPENDED|EXTENDED_STARTUPINFO_PRESENT,nullptr,dir.c_str(),&si.StartupInfo,&pi);
        DeleteProcThreadAttributeList(si.lpAttributeList);
        if (!ok) return "Cannot start adjacent basalt.exe";
        process.h=pi.hProcess;
        Handle thread{pi.hThread};
        writer.close(); reader.close();
        if (!AssignProcessToJobObject(job.h,process.h) || ResumeThread(thread.h)==DWORD(-1)) {
            TerminateProcess(process.h,1); stop(); return "Cannot start Qwen4 process job";
        }
        auto end=GetTickCount64()+300000;
        for (;;) {
            auto msg=line(end,[]{});
            if (msg.starts_with("ERR")) { stop(); return msg; }
            if (msg.starts_with("READY ")) {
                std::istringstream reply(msg.substr(6));
                if (reply>>capacity && capacity>0) return {};
                stop(); return "Invalid Qwen4 capacity";
            }
        }
    }
    template<class Token,class Cancel>
    std::string generate(const std::vector<int32_t>& ids,const SamplingParams& sp,RequestMetrics& m,
                         Token token,Cancel cancelled) {
        std::ostringstream cmd;
        cmd.imbue(std::locale::classic());
        cmd<<"GEN "<<sp.max_tokens<<" temperature="<<sp.temperature<<" top_p="<<sp.top_p<<" top_k="<<sp.top_k;
        for (size_t i=0;i<ids.size();++i) cmd<<(i?',':' ')<<ids[i];
        if (!send(cmd.str()+"\n")) return "Cannot send Qwen4 prompt";
        bool stopped=false;
        auto end=GetTickCount64()+300000;
        for (;;) {
            auto msg=line(end,[&]{
                if (!stopped && cancelled()) { send("STOP\n"); stopped=true; }
            });
            if (msg.starts_with("ERR")) return msg;
            if (msg.starts_with("DONE")) return {};
            if (msg.starts_with("REUSED ")) std::istringstream(msg.substr(7))>>m.reused_prompt_tokens;
            if (!stopped && msg.starts_with("T ")) {
                int id=-1;
                if (!(std::istringstream(msg.substr(2))>>id)) return "Bad Qwen4 token";
                if (!token(id)) { send("STOP\n"); stopped=true; }
            }
        }
    }
};
}
