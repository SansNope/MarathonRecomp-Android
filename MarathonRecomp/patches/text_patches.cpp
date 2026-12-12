#include "text_patches.h"
#include <api/Marathon.h>
#include <hid/hid.h>
#include <kernel/heap.h>
#include <kernel/memory.h>
#include <os/logger.h>
#include <user/config.h>

// Load text card.
PPC_FUNC_IMPL(__imp__sub_825ECB48);
PPC_FUNC(sub_825ECB48)
{
    auto* pMessage = (const char*)(base + ctx.r5.u32);
    const auto keyHash = HashStr(pMessage);
    void* pNewMessage = nullptr;

    for (auto& redirect : TextPatches::s_redirectedMessages)
    {
        if (keyHash != redirect.first)
            continue;

        pNewMessage = g_userHeap.Alloc(strlen(redirect.second) + 1);

        if (!pNewMessage)
            break;
        strcpy((char*)pNewMessage, redirect.second);

        ctx.r5.u32 = g_memory.MapVirtual(pNewMessage);
        break;
    }

    __imp__sub_825ECB48(ctx, base);

    if (pNewMessage)
        g_userHeap.Free(pNewMessage);

    if (!ctx.r3.u32)
        return;

    // Each card owns its replacement. A language change cannot invalidate live cards.
    const auto& replacements = Config::UsePS3TypoFixes ? TextPatches::s_replacedMessagesPS3 : TextPatches::s_replacedMessages;
    for (const auto& replacement : replacements)
    {
        if (keyHash != replacement.first)
            continue;

        auto* card = reinterpret_cast<boost::shared_ptr<Sonicteam::TextCard>*>(base + ctx.r3.u32)->get();
        if (!card)
            return;
        const auto text = TransformUTF8ToWString(Localise(replacement.second.pKey));
        const auto length = text.length() + 1;
        auto* guestText = static_cast<uint16_t*>(g_userHeap.Alloc(length * sizeof(uint16_t)));
        if (!guestText)
            return;
        for (size_t i = 0; i < length; ++i)
            guestText[i] = ByteSwap(static_cast<uint16_t>(text.c_str()[i]));

        auto resource = boost::make_shared<uint8_t>(reinterpret_cast<uint8_t*>(guestText), 0x820334C4);
        if (!resource.get())
        {
            g_userHeap.Free(guestText);
            return;
        }
        card->m_spResource = std::move(resource);
        card->m_pText = guestText;
        card->m_pVariables = reinterpret_cast<const char*>(0x8200139C);
        break;
    }
}

// Load text book.
PPC_FUNC_IMPL(__imp__sub_821735B8);
PPC_FUNC(sub_821735B8)
{
    auto* pTextBookPath = (const char*)(base + ctx.r5.u32);
    void* pNewTextBookPath = nullptr;

    if (Config::GetPreferredControllerIcons() == EControllerIcons::PlayStation)
    {
        static constexpr const char* MSG_HINT_PS3 = "text/msg_hint_ps3.mst";

        if (strcmp(pTextBookPath, "text/msg_hint_xenon.mst") == 0)
        {
            pNewTextBookPath = g_userHeap.Alloc(strlen(MSG_HINT_PS3) + 1);

            strcpy((char*)pNewTextBookPath, MSG_HINT_PS3);

            ctx.r5.u32 = g_memory.MapVirtual(pNewTextBookPath);
        }
    }

    __imp__sub_821735B8(ctx, base);

    if (!pNewTextBookPath)
        return;

    g_userHeap.Free(pNewTextBookPath);
}

// Sonicteam::GameImp::OpenHintWindow (speculatory)
PPC_FUNC_IMPL(__imp__sub_82173838);
PPC_FUNC(sub_82173838)
{
    if (!Config::Hints)
    {
        auto pMessage = (const char*)(base + ctx.r4.u32);

        // Block specific hints from volumes.
        for (auto& pattern : TextPatches::s_hintPatterns)
        {
            if (strcmpWildcard(pMessage, pattern))
            {
                LOGFN_UTILITY("Blocked hint: {}", pMessage);
                return;
            }
        }
    }

    __imp__sub_82173838(ctx, base);
}
