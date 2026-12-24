// FenOsa · 2026-12-23 · GPL-3.0
#include "include/sys/windows/Trust.h"

#include "include/sys/windows/Account.h"

#include <aclapi.h>
#include <sddl.h>

namespace Sys::Trust {
    namespace {
        bool onlyForbids(BYTE entryType) {
            return entryType == ACCESS_DENIED_ACE_TYPE || entryType == ACCESS_DENIED_CALLBACK_ACE_TYPE
                || entryType == ACCESS_DENIED_OBJECT_ACE_TYPE || entryType == ACCESS_DENIED_CALLBACK_OBJECT_ACE_TYPE;
        }

        bool isHarmless(const ACE_HEADER *header, ACCESS_MASK rights) {
            // Only for what will be created inside, or no permission at all.
            if ((header->AceFlags & INHERIT_ONLY_ACE) != 0 || onlyForbids(header->AceType)) return true;
            // All kinds of entries have the rights at the same place.
            const auto *entry = reinterpret_cast<const ACCESS_ALLOWED_ACE *>(header);
            if ((entry->Mask & rights) == 0) return true;
            // The account is there only in these two kinds. Whatever the others allow, they allow it to somebody unknown.
            if (header->AceType != ACCESS_ALLOWED_ACE_TYPE && header->AceType != ACCESS_ALLOWED_CALLBACK_ACE_TYPE) return false;
            return isTrusted(sidText(const_cast<DWORD *>(&entry->SidStart)));
        }
    }

    QString sidText(PSID sid) {
        LPWSTR text = nullptr;
        if (sid == nullptr || !IsValidSid(sid) || !ConvertSidToStringSidW(sid, &text)) return {};
        return QString::fromWCharArray(Win::Local<wchar_t>(text).get());
    }

    QString shownSid(const QString &sid) {
        return sid.isEmpty() ? QStringLiteral("an unknown account") : sid;
    }

    std::vector<BYTE> aboutToken(HANDLE token, TOKEN_INFORMATION_CLASS what) {
        DWORD size = 0;
        GetTokenInformation(token, what, nullptr, 0, &size);
        std::vector<BYTE> answer(size);
        if (size == 0 || !GetTokenInformation(token, what, answer.data(), size, &size)) return {};
        return answer;
    }

    QString userOf(HANDLE token) {
        const auto user = aboutToken(token, TokenUser);
        return user.empty() ? QString() : sidText(reinterpret_cast<const TOKEN_USER *>(user.data())->User.Sid);
    }

    bool isTrusted(const QString &sid) {
        return !sid.isEmpty() && (sid == kSystem || sid == kAdministrators || sid == Account::sid());
    }

    bool isClosedToOthers(PACL list, ACCESS_MASK rights) {
        if (list == nullptr) return false;
        for (DWORD index = 0; index < list->AceCount; ++index) {
            LPVOID entry = nullptr;
            if (!GetAce(list, index, &entry) || entry == nullptr) return false;
            if (!isHarmless(static_cast<const ACE_HEADER *>(entry), rights)) return false;
        }
        return true;
    }

    DWORD readRights(HANDLE object, SE_OBJECT_TYPE type, SECURITY_INFORMATION what, Rights &rights) {
        PSID owner = nullptr;
        PSECURITY_DESCRIPTOR memory = nullptr;
        rights = {};
        const DWORD error = GetSecurityInfo(object, type, what, &owner, nullptr, &rights.list, nullptr, &memory);
        if (error != ERROR_SUCCESS) return error;
        rights.memory.reset(memory);
        rights.owner = sidText(owner);
        return ERROR_SUCCESS;
    }

    QString errorText(DWORD code) {
        const QString words = Win::wordsFor(code);
        const QString number = QStringLiteral("error %1").arg(code);
        return words.isEmpty() ? number : QStringLiteral("%1 (%2)").arg(words, number);
    }
}
