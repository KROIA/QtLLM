#include "Dpapi.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dpapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "crypt32.lib")
#endif
#endif

namespace QtLLM
{
    namespace Dpapi
    {
#ifdef Q_OS_WIN
        QByteArray protect(const QByteArray& plain, const QByteArray& entropy, const wchar_t* description)
        {
            DATA_BLOB in{DWORD(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.constData()))};
            DATA_BLOB salt{DWORD(entropy.size()), reinterpret_cast<BYTE*>(const_cast<char*>(entropy.constData()))};
            DATA_BLOB out{};
            if (!CryptProtectData(&in, description, &salt, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
                return {};
            const QByteArray result(reinterpret_cast<const char*>(out.pbData), int(out.cbData));
            LocalFree(out.pbData);
            return result;
        }

        QByteArray unprotect(const QByteArray& sealed, const QByteArray& entropy)
        {
            DATA_BLOB in{DWORD(sealed.size()), reinterpret_cast<BYTE*>(const_cast<char*>(sealed.constData()))};
            DATA_BLOB salt{DWORD(entropy.size()), reinterpret_cast<BYTE*>(const_cast<char*>(entropy.constData()))};
            DATA_BLOB out{};
            if (!CryptUnprotectData(&in, nullptr, &salt, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
                return {};
            const QByteArray result(reinterpret_cast<const char*>(out.pbData), int(out.cbData));
            SecureZeroMemory(out.pbData, out.cbData);
            LocalFree(out.pbData);
            return result;
        }
#else
        QByteArray protect(const QByteArray& plain, const QByteArray&, const wchar_t*) { return plain; }

        QByteArray unprotect(const QByteArray& sealed, const QByteArray&) { return sealed; }
#endif
    }
}
