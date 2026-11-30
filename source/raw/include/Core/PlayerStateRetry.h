#pragma once

namespace PS::PlayerStateRetry {
// Automatic, quiet retry of a character the game refused while entering a world.
// Each player-state load result (/Script/Dominion.PersistenceSubsystem:OnPersistentStoreLoadPlayerResult)
// prepares a reflected LoadPlayerState call for the same save slot (a deep copy, not a native call).
// When the load is refused and RSSaves has queued its unequipped retry, Arm() schedules that call for the
// next engine tick. RSSaves then supplies the character with hand, ammo and quick slots unequipped.
// RSSaves never queues a second retry for a refused retry, so this cannot loop.
void Start();         // Safe during early startup: installation waits for OnUnrealInit().
void OnUnrealInit();  // Called once Unreal is initialized.
void Stop();
bool Arm() noexcept;   // True when a request for the refused load was captured and is now scheduled.
}
