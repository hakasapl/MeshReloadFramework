Scriptname MeshReloadFramework Hidden
{Reloads meshes in game after their bytes changed (a mod manager swap, a runtime patcher's new output), without a cell
or save reload. MeshReloadFramework.dll's exports, for scripts: each reload calls the export of its name, and the two
queries call MRF_ForEachLoadedModel.}

; The reloads only queue a request and return at once: it runs at the next frame, and requests that arrive meanwhile
; join the same pass. Each returns false when nothing was queued: an empty path, None, or no data loaded yet.

; Everything that shows the mesh loads it again from its current bytes. asPath is relative to Data, with or without the
; leading "meshes\"; forward slashes work too, which spares the escapes a backslash needs in a Papyrus string.
bool Function MRF_ReloadMesh(string asPath) global native

; The reference loads its 3D again (an actor rebuilds its parts, head and animation objects).
bool Function MRF_ReloadReference(ObjectReference akReference) global native

; Every loaded reference of the base loads its 3D again, and so does every actor part that comes from it (an armor,
; armor addon, weapon or light worn), every effect showing it (an art object) and every grass type of it. akBase is a
; base form, not a reference.
bool Function MRF_ReloadBase(Form akBase) global native

; Reloads the mesh, as MRF_ReloadMesh does, each time its loose file under Data changes (written, replaced or removed),
; once the file stopped changing. The game loads only the loose files it had at startup. False when no loose file is at
; the path (a file in an archive is not watched), or when the game reads the path from an archive instead. Watching a
; watched path again changes nothing and returns true.
bool Function MRF_WatchMesh(string asPath) global native

; Stops watching the path. False when it was not watched.
bool Function MRF_UnwatchMesh(string asPath) global native

; Reloads the reference, as MRF_ReloadReference does, each time a loose file of the models it shows now changes. False
; when the game reads none of them from a loose file. Runs on the main thread, so the call waits up to a frame.
bool Function MRF_WatchReference(ObjectReference akReference) global native

; Stops watching for the reference. False when it was not watched.
bool Function MRF_UnwatchReference(ObjectReference akReference) global native

; Reloads what comes from the base, as MRF_ReloadBase does, each time a loose file of the models that reload covers now
; changes. False when the game reads none of them from a loose file. Runs on the main thread, so the call waits up to a
; frame.
bool Function MRF_WatchBase(Form akBase) global native

; Stops watching for the base. False when it was not watched.
bool Function MRF_UnwatchBase(Form akBase) global native

; When requests are done (the pass that took them ran, and what it left for later reloaded too), the framework sends
; one SKSE mod event for each, for RegisterForModEvent:
;   MRF_MeshReloaded       strArg: the path, spelled as MRF_GetLoadedModels spells it; also for a watched file's change
;   MRF_ReferenceReloaded  sender: the reference; also for a watched reference's file change
;   MRF_BaseReloaded       sender: the base form; also for a watched base's file change
; Every caller's requests are sent, other mods' too: compare the path or the form with yours. For example:
;   RegisterForModEvent("MRF_MeshReloaded", "OnMeshReloaded")
;   Event OnMeshReloaded(string asEventName, string asPath, float afNumArg, Form akSender)
;       if asPath == "meshes\\clutter\\barrel01.nif"

; Not a reload: the path of each model the loaded game shows, once and sorted, spelled lowercase with backslashes under
; "meshes\". asFilter keeps the paths that contain it, case-insensitively; "" keeps all of them. Preloads and the
; particle pool are not listed. Runs on the main thread, so the call waits up to a frame.
string[] Function MRF_GetLoadedModels(string asFilter = "") global native

; Not a reload: the forms that own a model the loaded game shows at the path (a reference's base, an armor addon, an art
; object...), once each; empty when nothing shows the path or no form owns it (a facegen head, LOD). asPath as
; MRF_ReloadMesh takes it. Runs on the main thread, so the call waits up to a frame.
Form[] Function MRF_GetLoadedModelForms(string asPath) global native
