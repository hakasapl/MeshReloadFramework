#include "PCH.h"

#include "MenuReload.h"

#include <array>
#include <string_view>

namespace MRF::MenuReload {

namespace {

    constexpr std::array PREVIEW_MENUS {
        RE::InventoryMenu::MENU_NAME,
        RE::ContainerMenu::MENU_NAME,
        RE::BarterMenu::MENU_NAME,
        RE::GiftMenu::MENU_NAME,
        RE::MagicMenu::MENU_NAME,
        RE::CraftingMenu::MENU_NAME,
    };

    template <class Menu> auto openMenu() -> RE::GPtr<Menu>
    {
        auto* const ui = RE::UI::GetSingleton();
        return ui != nullptr && ui->IsMenuOpen(Menu::MENU_NAME) ? ui->GetMenu<Menu>() : RE::GPtr<Menu> {};
    }

    /// @brief The entry of the item an item list has selected, nullptr for none.
    auto selectedEntry(RE::ItemList* list) -> RE::InventoryEntryData*
    {
        auto* const item = list != nullptr ? list->GetSelectedItem() : nullptr;
        return item != nullptr ? item->data.objDesc : nullptr;
    }

    /// @brief What the open menu has selected, as its own preview update loads it: an inventory entry, or the magic
    /// menu's form; both null for a menu whose selection the reload cannot read (crafting).
    struct Selection {
        RE::InventoryEntryData* entry = nullptr;
        RE::TESForm* magicForm = nullptr;
    };

    auto selection() -> Selection
    {
        if (const auto menu = openMenu<RE::InventoryMenu>()) {
            return {.entry = selectedEntry(menu->GetRuntimeData().itemList)};
        }
        if (const auto menu = openMenu<RE::ContainerMenu>()) {
            return {.entry = selectedEntry(menu->GetRuntimeData().itemList)};
        }
        if (const auto menu = openMenu<RE::BarterMenu>()) {
            return {.entry = selectedEntry(menu->GetRuntimeData().itemList)};
        }
        if (const auto menu = openMenu<RE::GiftMenu>()) {
            return {.entry = selectedEntry(menu->GetRuntimeData().itemList)};
        }
        if (const auto menu = openMenu<RE::MagicMenu>()) {
            auto* const list = menu->GetRuntimeData().itemList;
            auto* const item = list != nullptr ? list->GetSelectedItem() : nullptr;
            return {.magicForm = item != nullptr ? item->data.baseForm : nullptr};
        }
        return {};
    }

}

auto isPreviewMenuOpen() -> bool
{
    auto* const ui = RE::UI::GetSingleton();
    return ui != nullptr
        && std::ranges::any_of(PREVIEW_MENUS, [ui](std::string_view menu) -> bool { return ui->IsMenuOpen(menu); });
}

auto release() -> Pending
{
    Pending pending;
    auto* const manager = RE::Inventory3DManager::GetSingleton();
    if (manager == nullptr || !isPreviewMenuOpen()) {
        return pending;
    }

    auto& models = manager->GetRuntimeData().loadedModels;
    if (models.empty()) {
        return pending;
    }
    pending.lightScheme = models.back().lightScheme;
    pending.shownItem = models.back().itemBase;
    manager->End3D();
    pending.isReleased = true;
    return pending;
}

void restore(const Pending& pending)
{
    auto* const manager = RE::Inventory3DManager::GetSingleton();
    if (!pending.isReleased || manager == nullptr || !isPreviewMenuOpen()) {
        return;
    }

    manager->Begin3D(pending.lightScheme);
    const auto [entry, magicForm] = selection();
    if (entry != nullptr) {
        manager->LoadInventoryItem(entry);
    } else if (magicForm != nullptr) {
        // The magic menu's own preview load (1.7.99 0x1409569B0), which takes the spell or power.
        using Fn = void (*)(RE::Inventory3DManager*, RE::TESForm*, RE::ExtraDataList*);
        static const REL::Relocation<Fn> loadMagicItem {REL::RelocationID(51211, 52089)};
        loadMagicItem(manager, magicForm, nullptr);
    } else if (auto* const object = pending.shownItem != nullptr ? pending.shownItem->As<RE::TESBoundObject>() : nullptr) {
        manager->LoadInventoryItem(object, nullptr);
    }
}

}
