#include <Common/MyInitGuid.h>
#include <7zip/Archive/IArchive.h>
#include <wrl/client.h>
#include <cstring>

namespace local::seven {
using namespace std;
using Microsoft::WRL::ComPtr;
static void check(HRESULT hr) {
    if (hr!=S_OK) throw runtime_error("Cannot read archive. Check format, integrity and encryption.");
}
struct Prop : PROPVARIANT {
    Prop() {PropVariantInit(this);}
    ~Prop() {PropVariantClear(this);}
    bool flag() const {return vt==VT_BOOL && boolVal!=0;}
};
// The synchronous handler is closed before the owning stack frame unwinds.
template<class T> struct Borrowed : T {
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** p) noexcept override {
        *p=nullptr;
        if (id!=IID_IUnknown && id!=iid()) return E_NOINTERFACE;
        *p=static_cast<T*>(this); AddRef(); return S_OK;
    }
    virtual const IID &iid() const=0;
    ULONG STDMETHODCALLTYPE AddRef() noexcept override {return 2;}
    ULONG STDMETHODCALLTYPE Release() noexcept override {return 1;}
};
struct Input final : Borrowed<IInStream> {
    HANDLE h;
    ULONGLONG start=GetTickCount64();
    explicit Input(const fs::path &path) {
        h=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE) throw runtime_error("Archive unavailable");
    }
    ~Input(){CloseHandle(h);}
    const IID &iid() const override {return IID_IInStream;}
    HRESULT STDMETHODCALLTYPE Read(void* data,UInt32 size,UInt32* processed) noexcept override {
        if(GetTickCount64()-start>20000) return E_ABORT;
        DWORD n=0; auto ok=ReadFile(h,data,size,&n,nullptr);
        if(processed)*processed=n;
        return ok?S_OK:E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE Seek(Int64 offset,UInt32 origin,UInt64* result) noexcept override {
        LARGE_INTEGER pos{},out{};pos.QuadPart=offset;
        if(!SetFilePointerEx(h,pos,&out,origin))return E_FAIL;
        if(result)*result=out.QuadPart;
        return S_OK;
    }
};
struct Output final : Borrowed<ISequentialOutStream> {
    string data;
    size_t limit{};
    const IID &iid() const override {return IID_ISequentialOutStream;}
    HRESULT STDMETHODCALLTYPE Write(const void *p,UInt32 n,UInt32 *written) noexcept override {
        if (n>limit-data.size()) return E_ABORT;
        try{data.append(static_cast<const char*>(p),n);}catch(...){return E_OUTOFMEMORY;}
        if(written)*written=n;
        return S_OK;
    }
};
struct Extract final : Borrowed<IArchiveExtractCallback> {
    Output out;
    bool ok=false;
    UInt32 index{};
    ULONGLONG start=GetTickCount64();
    const IID &iid() const override {return IID_IArchiveExtractCallback;}
    HRESULT STDMETHODCALLTYPE SetTotal(UInt64) noexcept override {return S_OK;}
    HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64*) noexcept override {return GetTickCount64()-start>20000?E_ABORT:S_OK;}
    HRESULT STDMETHODCALLTYPE PrepareOperation(Int32) noexcept override {return S_OK;}
    HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 code) noexcept override {if(code)return E_FAIL;ok=true;return S_OK;}
    HRESULT STDMETHODCALLTYPE GetStream(UInt32 i,ISequentialOutStream** stream,Int32 mode) noexcept override {
        *stream=nullptr;
        if(i==index && mode==0){out.AddRef();*stream=&out;}
        return S_OK;
    }
};
struct Reader {
    Input input;
    ComPtr<IInArchive> arc;
    UInt32 count{};
    explicit Reader(const fs::path &file):input(file) {
        static auto lib=LoadLibraryExW(sevenZip().c_str(),nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!lib)throw runtime_error("Missing 7zip/7z.dll");
        auto create=reinterpret_cast<HRESULT(WINAPI*)(const GUID*,const GUID*,void**)>(GetProcAddress(lib,"CreateObject"));
        auto formats=reinterpret_cast<HRESULT(WINAPI*)(UInt32*)>(GetProcAddress(lib,"GetNumberOfFormats"));
        auto prop=reinterpret_cast<HRESULT(WINAPI*)(UInt32,PROPID,PROPVARIANT*)>(GetProcAddress(lib,"GetHandlerProperty2"));
        if(!create || !formats || !prop)throw runtime_error("Invalid 7z.dll");
        UInt32 n=0;check(formats(&n));
        auto ext=file.extension().wstring().substr(1);
        CharLowerBuffW(ext.data(),DWORD(ext.size()));
        if(ext==L"jar" || ext==L"apk" || ext==L"nupkg") ext=L"zip";
        for(UInt32 i=0;i<n;++i){
            Prop extensions,cls;
            check(prop(i,NArchive::NHandlerPropID::kExtension,&extensions));
            if(extensions.vt!=VT_BSTR || !extensions.bstrVal)continue;
            wistringstream tokens(extensions.bstrVal);
            wstring token;
            while(tokens>>token && token!=ext){}
            if(token!=ext)continue;
            check(prop(i,NArchive::NHandlerPropID::kClassID,&cls));
            if(cls.vt!=VT_BSTR || SysStringByteLen(cls.bstrVal)!=sizeof(GUID))continue;
            GUID id;memcpy(&id,cls.bstrVal,sizeof(id));
            ComPtr<IInArchive> candidate;
            check(create(&id,&IID_IInArchive,reinterpret_cast<void**>(candidate.GetAddressOf())));
            check(input.Seek(0,FILE_BEGIN,nullptr));
            if(candidate->Open(&input,nullptr,nullptr)==S_OK){arc=candidate;break;}
        }
        if(!arc)throw runtime_error("Unsupported or damaged archive.");
        check(arc->GetNumberOfItems(&count));
        if(count>10000)throw runtime_error("Archive exceeds the 10,000 entry limit.");
    }
    ~Reader(){if(arc)arc->Close();}
    template<class F> void each(F visit){
        size_t budget=8*1024*1024;
        for(UInt32 i=0;i<count;++i){
            Prop path,dir,size,enc,sym,hard;
            check(arc->GetProperty(i,kpidPath,&path));
            if(path.vt!=VT_BSTR || !path.bstrVal) continue;
            auto len=SysStringLen(path.bstrVal);
            if(len>1024 || len!=wcslen(path.bstrVal))continue;
            if(len*2>budget)throw runtime_error("Archive listing too large");
            budget-=len*2;
            check(arc->GetProperty(i,kpidIsDir,&dir));
            check(arc->GetProperty(i,kpidEncrypted,&enc));
            check(arc->GetProperty(i,kpidSymLink,&sym));
            check(arc->GetProperty(i,kpidHardLink,&hard));
            if(enc.flag() || sym.vt==VT_BSTR || hard.vt==VT_BSTR)continue;
            check(arc->GetProperty(i,kpidSize,&size));
            if(!dir.flag() && size.vt!=VT_UI8)continue;
            visit(i,fs::path(path.bstrVal).make_preferred(),dir.flag(),dir.flag()?0:size.uhVal.QuadPart);
        }
    }
};
}
