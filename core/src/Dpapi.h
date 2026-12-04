#pragma once
#include <QByteArray>

// Internal: DPAPI sealing for the current Windows user, shared by
// OAuth2Session and CredentialStore. Not part of the public API.
// Elsewhere both functions return their input unchanged.
namespace QtLLM
{
    namespace Dpapi
    {
        // An empty result means the sealing failed. The description is stored
        // in the blob (Windows shows it nowhere unless asked).
        QByteArray protect(const QByteArray& plain, const QByteArray& entropy, const wchar_t* description);
        QByteArray unprotect(const QByteArray& sealed, const QByteArray& entropy);
    }
}
