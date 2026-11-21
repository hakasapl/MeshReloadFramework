#pragma once

// The item previews the inventory-style menus show (Inventory3DManager), reloaded with the menu open. Before the purge
// the preview lets go of its 3D as at the menu's close (End3D, 1.7.99 0x14093D940); after it the preview is set up again
// as at the menu's open (Begin3D) and shows the menu's selected item, loaded from the new files. Main thread, inside
// MRF::Reload's task.
namespace MRF::MenuReload {

/// @brief What release() let go of, for restore().
struct Pending {
    bool isReleased = false;
    RE::INTERFACE_LIGHT_SCHEME lightScheme {};
    RE::TESForm* shownItem = nullptr; // The preview's last item, for a menu whose selection cannot be read.
};

/// @brief Whether a menu that shows an Inventory3DManager preview is open: inventory, container, barter, gift, magic or
/// crafting.
[[nodiscard]] auto isPreviewMenuOpen() -> bool;

/// @brief Before the purge: the preview lets go of its models when one of those menus is open.
[[nodiscard]] auto release() -> Pending;

/// @brief After the purge: sets the preview up again and loads the selected item.
void restore(const Pending& pending);

}
