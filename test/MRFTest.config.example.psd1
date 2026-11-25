# Copy to MRFTest.config.psd1 (ignored by git) and fill in your setup. Anything left out keeps its default
# (Import-MRFConfig in MRFTest.psm1).
@{
    # Mod Organizer 2 and the instance the tests run in. The run backs up the profile and restores it afterwards.
    ModOrganizer = "<path to ModOrganizer.exe>"
    Instance     = "<instance folder, the one holding mods\ and profiles\>"
    InstanceName = "<instance name, empty for a portable instance>"
    Profile      = "Default"
    Executable   = "SKSE"

    # The mod folder that holds the framework: the run copies the build into its SKSE\Plugins and puts the old files
    # back afterwards. The test plugin goes into a mod folder of its own that the run creates and removes.
    FrameworkMod = "MeshReloadFramework"
    TestMod      = "MRFTest"

    # The save the run loads, by file name without extension. Left out: MRFTest, the repo's (test\save, made at
    # WhiterunOrigin by New-MRFSave), which the run copies into the saves folder each time. Another save has to be in a
    # town (the cases were written in Whiterun's market) and stay in the saves folder.
    # Save       = "MRFTest"

    # GOG installs keep their saves and logs under "Skyrim Special Edition GOG".
    # GameFolderName = "Skyrim Special Edition"
}
