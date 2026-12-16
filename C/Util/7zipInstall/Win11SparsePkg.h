/* Win11SparsePkg.h - Windows 11 sparse package registration helpers */

#ifndef ZIP7_INC_WIN11_SPARSE_PKG_H
#define ZIP7_INC_WIN11_SPARSE_PKG_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

HRESULT Win11_InstallSparsePackage(LPCWSTR installDir);
HRESULT Win11_UninstallSparsePackage(LPCWSTR installDir);

#ifdef __cplusplus
}
#endif

#endif
