// Win11SparsePkg.cpp - Native Windows 11 sparse package registration (no PowerShell dependency)

#pragma warning(push)
#pragma warning(disable: 4061 4265 4365 4514 4625 4626 4668 4710 4711 4820 4865 5026 5027 5039 5045 5204 5220 5256 5262 5264)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincrypt.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.foundation.h>
#include <windows.management.deployment.h>

#include "Win11SparsePkg.h"

namespace WFD = ABI::Windows::Foundation;
namespace WFC = ABI::Windows::Foundation::Collections;
namespace WMD = ABI::Windows::Management::Deployment;
namespace WAM = ABI::Windows::ApplicationModel;

typedef __FIAsyncOperationWithProgress_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress
    IDeployOp;
typedef __FIAsyncOperationWithProgressCompletedHandler_2_Windows__CManagement__CDeployment__CDeploymentResult_Windows__CManagement__CDeployment__CDeploymentProgress
    IDeployCompletedHandler;

static const WCHAR k_PkgName[] = L"7-Zip.ShellExtension";
static const WCHAR k_MsixFileName[] = L"7-Zip.ShellExtension.msix";
static const WCHAR k_CerFileName[] = L"7-Zip.ShellExtension.cer";

typedef LONG (WINAPI *PFN_RtlGetVersion)(OSVERSIONINFOW *);
typedef HRESULT (WINAPI *PFN_RoInitialize)(RO_INIT_TYPE);
typedef void (WINAPI *PFN_RoUninitialize)(void);
typedef HRESULT (WINAPI *PFN_RoActivateInstance)(HSTRING, IInspectable **);
typedef HRESULT (WINAPI *PFN_RoGetActivationFactory)(HSTRING, REFIID, void **);
typedef HRESULT (WINAPI *PFN_WindowsCreateString)(PCNZWCH, UINT32, HSTRING *);
typedef HRESULT (WINAPI *PFN_WindowsDeleteString)(HSTRING);
typedef PCWSTR (WINAPI *PFN_WindowsGetStringRawBuffer)(HSTRING, UINT32 *);
typedef HRESULT (STDAPICALLTYPE *PFN_UrlCreateFromPathW)(PCWSTR, PWSTR, DWORD *, DWORD);
typedef HCERTSTORE (WINAPI *PFN_CertOpenStore)(LPCSTR, DWORD, HCRYPTPROV_LEGACY, DWORD, const void *);
typedef BOOL (WINAPI *PFN_CertAddEncodedCertificateToStore)(HCERTSTORE, DWORD, const BYTE *, DWORD, DWORD, PCCERT_CONTEXT *);
typedef PCCERT_CONTEXT (WINAPI *PFN_CertCreateCertificateContext)(DWORD, const BYTE *, DWORD);
typedef BOOL (WINAPI *PFN_CertGetCertificateContextProperty)(PCCERT_CONTEXT, DWORD, void *, DWORD *);
typedef PCCERT_CONTEXT (WINAPI *PFN_CertFindCertificateInStore)(HCERTSTORE, DWORD, DWORD, DWORD, const void *, PCCERT_CONTEXT);
typedef BOOL (WINAPI *PFN_CertDeleteCertificateFromStore)(PCCERT_CONTEXT);
typedef BOOL (WINAPI *PFN_CertFreeCertificateContext)(PCCERT_CONTEXT);
typedef BOOL (WINAPI *PFN_CertCloseStore)(HCERTSTORE, DWORD);

struct CombaseApi
{
  HMODULE hCombase;
  HMODULE hShlwapi;
  PFN_RoInitialize RoInitialize;
  PFN_RoUninitialize RoUninitialize;
  PFN_RoActivateInstance RoActivateInstance;
  PFN_RoGetActivationFactory RoGetActivationFactory;
  PFN_WindowsCreateString WindowsCreateString;
  PFN_WindowsDeleteString WindowsDeleteString;
  PFN_WindowsGetStringRawBuffer WindowsGetStringRawBuffer;
  PFN_UrlCreateFromPathW UrlCreateFromPathW;

  CombaseApi(): hCombase(NULL), hShlwapi(NULL) {}

  ~CombaseApi()
  {
    if (hShlwapi) FreeLibrary(hShlwapi);
    if (hCombase) FreeLibrary(hCombase);
  }

  bool Load()
  {
    hCombase = LoadLibraryW(L"combase.dll");
    hShlwapi = LoadLibraryW(L"shlwapi.dll");
    if (!hCombase || !hShlwapi)
      return false;

    RoInitialize = (PFN_RoInitialize)(void *)GetProcAddress(hCombase, "RoInitialize");
    RoUninitialize = (PFN_RoUninitialize)(void *)GetProcAddress(hCombase, "RoUninitialize");
    RoActivateInstance = (PFN_RoActivateInstance)(void *)GetProcAddress(hCombase, "RoActivateInstance");
    RoGetActivationFactory = (PFN_RoGetActivationFactory)(void *)GetProcAddress(hCombase, "RoGetActivationFactory");
    WindowsCreateString = (PFN_WindowsCreateString)(void *)GetProcAddress(hCombase, "WindowsCreateString");
    WindowsDeleteString = (PFN_WindowsDeleteString)(void *)GetProcAddress(hCombase, "WindowsDeleteString");
    WindowsGetStringRawBuffer = (PFN_WindowsGetStringRawBuffer)(void *)GetProcAddress(hCombase, "WindowsGetStringRawBuffer");
    UrlCreateFromPathW = (PFN_UrlCreateFromPathW)(void *)GetProcAddress(hShlwapi, "UrlCreateFromPathW");

    return RoInitialize && RoUninitialize && RoActivateInstance && RoGetActivationFactory
        && WindowsCreateString && WindowsDeleteString && WindowsGetStringRawBuffer
        && UrlCreateFromPathW;
  }
};

static bool IsWindows11OrLater()
{
  HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
  if (!hNtdll)
    return false;
  PFN_RtlGetVersion pfn = (PFN_RtlGetVersion)(void *)GetProcAddress(hNtdll, "RtlGetVersion");
  if (!pfn)
    return false;
  OSVERSIONINFOW osvi;
  ZeroMemory(&osvi, sizeof(osvi));
  osvi.dwOSVersionInfoSize = sizeof(osvi);
  if (pfn(&osvi) != 0)
    return false;
  return (osvi.dwMajorVersion > 10) || (osvi.dwMajorVersion == 10 && osvi.dwBuildNumber >= 22000);
}

static bool FileExistsW(LPCWSTR filePath)
{
  const DWORD attr = GetFileAttributesW(filePath);
  return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0);
}

static void BuildChildPath(WCHAR *dest, size_t destChars, LPCWSTR dir, LPCWSTR name)
{
  dest[0] = 0;
  size_t len = (size_t)lstrlenW(dir);
  if (len + (size_t)lstrlenW(name) + 2 >= destChars)
    return;
  lstrcpyW(dest, dir);
  if (len > 0 && dest[len - 1] != L'\\' && dest[len - 1] != L'/')
  {
    dest[len++] = L'\\';
    dest[len] = 0;
  }
  lstrcatW(dest, name);
}

static HRESULT ImportCerToTrustedPeople(LPCWSTR cerPath)
{
  if (!FileExistsW(cerPath))
    return S_OK;

  HMODULE hCrypt = LoadLibraryW(L"crypt32.dll");
  if (!hCrypt)
    return HRESULT_FROM_WIN32(GetLastError());

  PFN_CertOpenStore pOpen = (PFN_CertOpenStore)(void *)GetProcAddress(hCrypt, "CertOpenStore");
  PFN_CertAddEncodedCertificateToStore pAdd = (PFN_CertAddEncodedCertificateToStore)(void *)GetProcAddress(hCrypt, "CertAddEncodedCertificateToStore");
  PFN_CertCloseStore pClose = (PFN_CertCloseStore)(void *)GetProcAddress(hCrypt, "CertCloseStore");

  HRESULT hr = E_FAIL;
  if (pOpen && pAdd && pClose)
  {
    HANDLE hFile = CreateFileW(cerPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE)
    {
      const DWORD fileSize = GetFileSize(hFile, NULL);
      if (fileSize > 0 && fileSize < (1u << 20))
      {
        BYTE *buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, fileSize);
        if (buf)
        {
          DWORD bytesRead = 0;
          if (ReadFile(hFile, buf, fileSize, &bytesRead, NULL) && bytesRead == fileSize)
          {
            HCERTSTORE hStore = pOpen(
                CERT_STORE_PROV_SYSTEM_W,
                0,
                0,
                CERT_SYSTEM_STORE_LOCAL_MACHINE | CERT_STORE_OPEN_EXISTING_FLAG,
                L"TrustedPeople");
            if (hStore)
            {
              if (pAdd(hStore, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, buf, fileSize, CERT_STORE_ADD_REPLACE_EXISTING, NULL))
                hr = S_OK;
              else
                hr = HRESULT_FROM_WIN32(GetLastError());
              pClose(hStore, 0);
            }
            else
              hr = HRESULT_FROM_WIN32(GetLastError());
          }
          else
            hr = HRESULT_FROM_WIN32(GetLastError());
          HeapFree(GetProcessHeap(), 0, buf);
        }
        else
          hr = E_OUTOFMEMORY;
      }
      CloseHandle(hFile);
    }
    else
      hr = HRESULT_FROM_WIN32(GetLastError());
  }

  FreeLibrary(hCrypt);
  return hr;
}

static HRESULT RemoveCerFromTrustedPeople(LPCWSTR cerPath)
{
  if (!FileExistsW(cerPath))
    return S_OK;

  HMODULE hCrypt = LoadLibraryW(L"crypt32.dll");
  if (!hCrypt)
    return HRESULT_FROM_WIN32(GetLastError());

  PFN_CertOpenStore pOpen = (PFN_CertOpenStore)(void *)GetProcAddress(hCrypt, "CertOpenStore");
  PFN_CertCreateCertificateContext pCreate = (PFN_CertCreateCertificateContext)(void *)GetProcAddress(hCrypt, "CertCreateCertificateContext");
  PFN_CertGetCertificateContextProperty pGetProp = (PFN_CertGetCertificateContextProperty)(void *)GetProcAddress(hCrypt, "CertGetCertificateContextProperty");
  PFN_CertFindCertificateInStore pFind = (PFN_CertFindCertificateInStore)(void *)GetProcAddress(hCrypt, "CertFindCertificateInStore");
  PFN_CertDeleteCertificateFromStore pDelete = (PFN_CertDeleteCertificateFromStore)(void *)GetProcAddress(hCrypt, "CertDeleteCertificateFromStore");
  PFN_CertFreeCertificateContext pFree = (PFN_CertFreeCertificateContext)(void *)GetProcAddress(hCrypt, "CertFreeCertificateContext");
  PFN_CertCloseStore pClose = (PFN_CertCloseStore)(void *)GetProcAddress(hCrypt, "CertCloseStore");

  HRESULT hr = E_FAIL;
  if (pOpen && pCreate && pGetProp && pFind && pDelete && pFree && pClose)
  {
    HANDLE hFile = CreateFileW(cerPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile != INVALID_HANDLE_VALUE)
    {
      const DWORD fileSize = GetFileSize(hFile, NULL);
      if (fileSize > 0 && fileSize < (1u << 20))
      {
        BYTE *buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, fileSize);
        if (buf)
        {
          DWORD bytesRead = 0;
          if (ReadFile(hFile, buf, fileSize, &bytesRead, NULL) && bytesRead == fileSize)
          {
            PCCERT_CONTEXT pCert = pCreate(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, buf, fileSize);
            if (pCert)
            {
              BYTE sha1[20];
              DWORD sha1Len = sizeof(sha1);
              if (pGetProp(pCert, CERT_SHA1_HASH_PROP_ID, sha1, &sha1Len))
              {
                HCERTSTORE hStore = pOpen(
                    CERT_STORE_PROV_SYSTEM_W,
                    0,
                    0,
                    CERT_SYSTEM_STORE_LOCAL_MACHINE | CERT_STORE_OPEN_EXISTING_FLAG,
                    L"TrustedPeople");
                if (hStore)
                {
                  CRYPT_HASH_BLOB blob;
                  blob.cbData = sha1Len;
                  blob.pbData = sha1;
                  PCCERT_CONTEXT found = pFind(
                      hStore,
                      X509_ASN_ENCODING | PKCS_7_ASN_ENCODING,
                      0,
                      CERT_FIND_SHA1_HASH,
                      &blob,
                      NULL);
                  if (found)
                  {
                    // CertDeleteCertificateFromStore always frees the context.
                    hr = pDelete(found) ? S_OK : HRESULT_FROM_WIN32(GetLastError());
                  }
                  else
                  {
                    hr = S_OK;
                  }
                  pClose(hStore, 0);
                }
                else
                  hr = HRESULT_FROM_WIN32(GetLastError());
              }
              else
                hr = HRESULT_FROM_WIN32(GetLastError());
              pFree(pCert);
            }
            else
              hr = HRESULT_FROM_WIN32(GetLastError());
          }
          else
            hr = HRESULT_FROM_WIN32(GetLastError());
          HeapFree(GetProcessHeap(), 0, buf);
        }
        else
          hr = E_OUTOFMEMORY;
      }
      CloseHandle(hFile);
    }
    else
      hr = HRESULT_FROM_WIN32(GetLastError());
  }

  FreeLibrary(hCrypt);
  return hr;
}

class CDeployCompletedHandler final : public IDeployCompletedHandler
{
  LONG _refCount;
  HANDLE _hEvent;
public:
  explicit CDeployCompletedHandler(HANDLE hEvent): _refCount(1), _hEvent(hEvent) {}
  ~CDeployCompletedHandler() {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
  {
    if (!ppv)
      return E_POINTER;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(IDeployCompletedHandler)) || IsEqualIID(riid, IID_IAgileObject))
    {
      *ppv = static_cast<IDeployCompletedHandler *>(this);
      AddRef();
      return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override
  {
    return (ULONG)InterlockedIncrement(&_refCount);
  }

  ULONG STDMETHODCALLTYPE Release() override
  {
    const ULONG c = (ULONG)InterlockedDecrement(&_refCount);
    if (c == 0)
      delete this;
    return c;
  }

  HRESULT STDMETHODCALLTYPE Invoke(IDeployOp * /* asyncInfo */, AsyncStatus /* status */) override
  {
    SetEvent(_hEvent);
    return S_OK;
  }
};

static HRESULT WaitForDeploymentOp(IDeployOp *op)
{
  HANDLE hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
  if (!hEvent)
    return HRESULT_FROM_WIN32(GetLastError());

  CDeployCompletedHandler *handler = new CDeployCompletedHandler(hEvent);
  HRESULT hr = op->put_Completed(handler);
  handler->Release();

  if (SUCCEEDED(hr))
  {
    const DWORD waitRes = WaitForSingleObject(hEvent, 120000);
    if (waitRes != WAIT_OBJECT_0)
      hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    else
    {
      WMD::IDeploymentResult *result = NULL;
      hr = op->GetResults(&result);
      if (SUCCEEDED(hr) && result)
      {
        HRESULT extHr = S_OK;
        if (SUCCEEDED(result->get_ExtendedErrorCode(&extHr)) && FAILED(extHr))
          hr = extHr;
        result->Release();
      }
      else
      {
        IAsyncInfo *info = NULL;
        if (SUCCEEDED(op->QueryInterface(IID_PPV_ARGS(&info))) && info)
        {
          HRESULT errCode = S_OK;
          if (SUCCEEDED(info->get_ErrorCode(&errCode)) && FAILED(errCode))
            hr = errCode;
          info->Release();
        }
      }
    }
  }

  CloseHandle(hEvent);
  return hr;
}

static HRESULT CreateUriFromWinPath(CombaseApi &api, WFD::IUriRuntimeClassFactory *uriFactory, LPCWSTR winPath, WFD::IUriRuntimeClass **ppUri)
{
  *ppUri = NULL;
  WCHAR urlBuf[2084];
  DWORD urlLen = (DWORD)(sizeof(urlBuf) / sizeof(urlBuf[0]));
  HRESULT hr = api.UrlCreateFromPathW(winPath, urlBuf, &urlLen, 0);
  if (FAILED(hr))
    return hr;

  HSTRING hUrl = NULL;
  hr = api.WindowsCreateString(urlBuf, (UINT32)lstrlenW(urlBuf), &hUrl);
  if (FAILED(hr))
    return hr;

  hr = uriFactory->CreateUri(hUrl, ppUri);
  api.WindowsDeleteString(hUrl);
  return hr;
}

static HRESULT RemoveExistingPackages(CombaseApi &api, WMD::IPackageManager *pm)
{
  __FIIterable_1_Windows__CApplicationModel__CPackage *packages = NULL;
  HRESULT hr = pm->FindPackagesByUserSecurityId(NULL, &packages);
  if (FAILED(hr) || !packages)
    return hr;

  __FIIterator_1_Windows__CApplicationModel__CPackage *iter = NULL;
  hr = packages->First(&iter);
  if (SUCCEEDED(hr) && iter)
  {
    boolean hasCurrent = FALSE;
    while (SUCCEEDED(iter->get_HasCurrent(&hasCurrent)) && hasCurrent)
    {
      WAM::IPackage *pkg = NULL;
      if (SUCCEEDED(iter->get_Current(&pkg)) && pkg)
      {
        WAM::IPackageId *pkgId = NULL;
        if (SUCCEEDED(pkg->get_Id(&pkgId)) && pkgId)
        {
          HSTRING hName = NULL;
          if (SUCCEEDED(pkgId->get_Name(&hName)) && hName)
          {
            PCWSTR name = api.WindowsGetStringRawBuffer(hName, NULL);
            if (name && lstrcmpiW(name, k_PkgName) == 0)
            {
              HSTRING hFullName = NULL;
              if (SUCCEEDED(pkgId->get_FullName(&hFullName)) && hFullName)
              {
                IDeployOp *rmOp = NULL;
                if (SUCCEEDED(pm->RemovePackageAsync(hFullName, &rmOp)) && rmOp)
                {
                  WaitForDeploymentOp(rmOp);
                  rmOp->Release();
                }
                api.WindowsDeleteString(hFullName);
              }
            }
            api.WindowsDeleteString(hName);
          }
          pkgId->Release();
        }
        pkg->Release();
      }
      boolean moved = FALSE;
      if (FAILED(iter->MoveNext(&moved)) || !moved)
        break;
    }
    iter->Release();
  }

  packages->Release();
  return S_OK;
}

struct WorkerArgs
{
  bool install;
  WCHAR installDir[MAX_PATH * 2 + 16];
  HRESULT hr;
};

static DWORD WINAPI SparsePkgWorkerThread(LPVOID param)
{
  WorkerArgs *args = (WorkerArgs *)param;
  args->hr = S_OK;

  CombaseApi api;
  if (!api.Load())
  {
    args->hr = E_NOINTERFACE;
    return 0;
  }

  HRESULT hr = api.RoInitialize(RO_INIT_MULTITHREADED);
  if (FAILED(hr))
  {
    args->hr = hr;
    return 0;
  }

  HSTRING hPmClass = NULL;
  hr = api.WindowsCreateString(
      RuntimeClass_Windows_Management_Deployment_PackageManager,
      (UINT32)lstrlenW(RuntimeClass_Windows_Management_Deployment_PackageManager),
      &hPmClass);

  IInspectable *pmInsp = NULL;
  if (SUCCEEDED(hr))
    hr = api.RoActivateInstance(hPmClass, &pmInsp);
  if (hPmClass)
    api.WindowsDeleteString(hPmClass);

  WMD::IPackageManager *pm = NULL;
  if (SUCCEEDED(hr) && pmInsp)
    hr = pmInsp->QueryInterface(IID_PPV_ARGS(&pm));

  if (SUCCEEDED(hr) && pm)
  {
    RemoveExistingPackages(api, pm);

    if (args->install)
    {
      WCHAR msixPath[MAX_PATH * 2 + 64];
      BuildChildPath(msixPath, sizeof(msixPath) / sizeof(msixPath[0]), args->installDir, k_MsixFileName);

      WMD::IPackageManager9 *pm9 = NULL;
      hr = pm->QueryInterface(IID_PPV_ARGS(&pm9));

      HSTRING hUriClass = NULL;
      WFD::IUriRuntimeClassFactory *uriFactory = NULL;
      if (SUCCEEDED(hr))
      {
        hr = api.WindowsCreateString(
            RuntimeClass_Windows_Foundation_Uri,
            (UINT32)lstrlenW(RuntimeClass_Windows_Foundation_Uri),
            &hUriClass);
        if (SUCCEEDED(hr))
          hr = api.RoGetActivationFactory(hUriClass, IID_PPV_ARGS(&uriFactory));
        if (hUriClass)
          api.WindowsDeleteString(hUriClass);
      }

      HSTRING hOptClass = NULL;
      IInspectable *optInsp = NULL;
      WMD::IAddPackageOptions *addOpts = NULL;
      if (SUCCEEDED(hr))
      {
        hr = api.WindowsCreateString(
            RuntimeClass_Windows_Management_Deployment_AddPackageOptions,
            (UINT32)lstrlenW(RuntimeClass_Windows_Management_Deployment_AddPackageOptions),
            &hOptClass);
        if (SUCCEEDED(hr))
          hr = api.RoActivateInstance(hOptClass, &optInsp);
        if (hOptClass)
          api.WindowsDeleteString(hOptClass);
        if (SUCCEEDED(hr) && optInsp)
          hr = optInsp->QueryInterface(IID_PPV_ARGS(&addOpts));
      }

      WFD::IUriRuntimeClass *msixUri = NULL;
      WFD::IUriRuntimeClass *extUri = NULL;
      if (SUCCEEDED(hr))
        hr = CreateUriFromWinPath(api, uriFactory, msixPath, &msixUri);
      if (SUCCEEDED(hr))
        hr = CreateUriFromWinPath(api, uriFactory, args->installDir, &extUri);

      if (SUCCEEDED(hr))
      {
        addOpts->put_ExternalLocationUri(extUri);
        addOpts->put_ForceUpdateFromAnyVersion(TRUE);

        IDeployOp *addOp = NULL;
        hr = pm9->AddPackageByUriAsync(msixUri, addOpts, &addOp);
        if (SUCCEEDED(hr) && addOp)
        {
          hr = WaitForDeploymentOp(addOp);
          addOp->Release();
        }
      }

      if (extUri) extUri->Release();
      if (msixUri) msixUri->Release();
      if (addOpts) addOpts->Release();
      if (optInsp) optInsp->Release();
      if (uriFactory) uriFactory->Release();
      if (pm9) pm9->Release();
    }
  }

  if (pm) pm->Release();
  if (pmInsp) pmInsp->Release();
  api.RoUninitialize();
  args->hr = hr;
  return 0;
}

static HRESULT RunOnMtaThread(bool install, LPCWSTR installDir)
{
  WorkerArgs args;
  ZeroMemory(&args, sizeof(args));
  args.install = install;
  if (installDir)
    lstrcpynW(args.installDir, installDir, (int)(sizeof(args.installDir) / sizeof(args.installDir[0])));

  HANDLE hThread = CreateThread(NULL, 0, SparsePkgWorkerThread, &args, 0, NULL);
  if (!hThread)
    return HRESULT_FROM_WIN32(GetLastError());

  WaitForSingleObject(hThread, 125000);
  CloseHandle(hThread);
  return args.hr;
}

extern "C" HRESULT Win11_InstallSparsePackage(LPCWSTR installDir)
{
  if (!IsWindows11OrLater() || !installDir || !installDir[0])
    return S_OK;

  WCHAR msixPath[MAX_PATH * 2 + 64];
  BuildChildPath(msixPath, sizeof(msixPath) / sizeof(msixPath[0]), installDir, k_MsixFileName);
  if (!FileExistsW(msixPath))
    return S_OK;

  WCHAR cerPath[MAX_PATH * 2 + 64];
  BuildChildPath(cerPath, sizeof(cerPath) / sizeof(cerPath[0]), installDir, k_CerFileName);
  ImportCerToTrustedPeople(cerPath);

  return RunOnMtaThread(true, installDir);
}

extern "C" HRESULT Win11_UninstallSparsePackage(LPCWSTR installDir)
{
  HRESULT hr = S_OK;
  if (IsWindows11OrLater())
    hr = RunOnMtaThread(false, NULL);

  if (installDir && installDir[0])
  {
    WCHAR cerPath[MAX_PATH * 2 + 64];
    BuildChildPath(cerPath, sizeof(cerPath) / sizeof(cerPath[0]), installDir, k_CerFileName);
    RemoveCerFromTrustedPeople(cerPath);
  }

  return hr;
}

#pragma warning(pop)
