# XR Terrain Demo

Grows a small, photorealistic landscape on a real table, floor or bed in front of you.

It runs in two places, from the same terrain, rendering and control panel code:

- **Android XR**, as a native OpenXR and Vulkan app. It finds surfaces in the room, places the terrain on one, and hides the parts that are behind real objects or your hands.
- **Windows**, in an ordinary window with a mouse and keyboard. It needs no headset, which makes it handy for working on the terrain itself.

This is a port of the DirectX version of [HoloLensTerrainGenDemo](https://github.com/Traagen/HoloLensTerrainGenDemo).

**Built with AI:** Claude, through Claude Code, wrote the code and this readme. Traagen directed the work, made the decisions and tested it on the headset.

![The Windows version, with glaciers on mountains made by uplift and rivers](docs/terrain.jpg)

## Features

- Several terrain generators:
  - **Faults**, from the original demo, which adds up many random fault lines.
  - **Noise**, which shapes white noise with a pink noise filter through a 2D FFT.
  - **Ridged noise**, which folds noise into sharp crests and bends them into winding mountain ranges.
  - **Uplift and rivers**, where mountains rise while rivers cut branching valleys into them.
  - **Space colonization**, which grows ridges from summits the way veins grow in a leaf, and turns the branches into mountains.
  - **Sand dunes**, which the wind piles up and keeps moving while you watch.
- Optional **volcanoes** with glowing lava flows, and **impact craters**, on top of any terrain but the dunes.
- Optional **ice ages**: glaciers grow, flow downhill, carve out hollows and wide valleys, pile up moraines, and melt again. Their meltwater spreads gravel over the valleys below. The ice moves by [iSOSIA](https://doi.org/10.1029/2010JF001900), a model from glacier research.
- Erosion by simulated raindrops, which carve gullies and fill hollows.
- Photoscanned grass, soil, rock, scree, sand, snow and ice, placed by height, slope and what the erosion did.
- Soft shadows and sky light, recalculated whenever the terrain changes.
- Terrains from 15 cm a side up to 8.5 m², enough to cover a full-size snooker table with its rails.
- A control panel with sliders for size, height, the generator, the landmarks and the glaciers. Its first page shows which of these are in use.

## Windows

### You need

- Windows 10 or 11 on a 64-bit PC, and a graphics driver with Vulkan 1.1
- [Visual Studio](https://visualstudio.microsoft.com/downloads/) or its Build Tools, with **Desktop development with C++**
- Two packages from the Android SDK, which provide the shader compiler, the Vulkan headers and the build tools:
  - NDK 29.0.14206865
  - CMake 3.31.6

The easiest way to get the SDK packages is [Android Studio](https://developer.android.com/studio): open **SDK Manager > SDK Tools** and tick **Show Package Details** to choose the exact versions. You don't need the Vulkan SDK.

### Build and run

In PowerShell, from the project folder:

```powershell
$env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk"   # wherever your Android SDK is
.\windows\run.bat          # builds, then starts the app
.\windows\run.bat build    # only builds
.\windows\run.bat test     # tests the surface detection and the terrain, in about a minute
```

The program ends up in `windows\build\TerrainDemo.exe`. Close it before you build again, because Windows can't replace a program that is running.

### Controls

| Input | Action |
|---|---|
| Drag | Turn the view |
| Right-drag or middle-drag | Move the view |
| Mouse wheel | Zoom |
| Left / Right | Change the width |
| Up / Down | Change the depth |
| Page Up / Page Down | Change the height |
| R or Space | Grow a new terrain |
| Ctrl+Z | Undo |
| G | Show or hide the generator settings |
| L | Show or hide the landmark settings |
| I | Show or hide the glacier settings |
| P | Show the panel in the room, as on the headset. Drag the bar below it or its title to move it |
| Home | Reset the view |

## Android XR

### You need

- An Android XR headset or glasses with Android 14 (API 34) or later, OpenXR 1.1 and Vulkan 1.1. The app is developed on the XREAL Aura and hasn't been tried on other devices. The Android XR emulator doesn't support OpenXR apps.
- JDK 17 or later. The one inside Android Studio works.
- The Android SDK with these packages:
  - Android SDK Platform 37
  - Android SDK Build-Tools 37.0.0
  - Android SDK Platform-Tools
  - NDK 29.0.14206865
  - CMake 3.31.6

The Gradle wrapper downloads Gradle and the OpenXR loader by itself.

### Build

In PowerShell, from the project folder:

```powershell
$env:JAVA_HOME = "C:\Program Files\Android\Android Studio\jbr"   # or another JDK
$env:ANDROID_HOME = "$env:LOCALAPPDATA\Android\Sdk"
.\gradlew.bat assembleDebug
```

This makes `app\build\outputs\apk\debug\app-debug.apk`. You can also open the project folder in Android Studio and press **Run**.

### Install and run

1. On the headset, turn on developer options and USB debugging.
2. Connect it to the PC and accept the prompt on the headset.
3. Install and start the app:

```powershell
$adb = "$env:ANDROID_HOME\platform-tools\adb.exe"
& $adb install -r app\build\outputs\apk\debug\app-debug.apk
& $adb shell am start -n com.traagen.xrterraindemo/android.app.NativeActivity
```

After that you can also start it from the headset's app list, as **XR Terrain**.

The app asks for two permissions:

| Permission | Used for | Without it |
|---|---|---|
| Scene understanding | Finding surfaces, and hiding the terrain behind real objects | A 1 x 0.75 m terrain floats in front of you |
| Hand tracking | Hiding the terrain behind your hands | Your hands don't cover the terrain properly |

A headset that lacks one of these abilities runs the app in the same way, without it. Without hand gestures, it needs controllers.

### Controls

1. Look around slowly, so that the headset can map the room. Surfaces with enough room get an outline.
2. Point at a surface and look towards it. A preview shows where the terrain will go.
3. Pinch and hold for half a second to place it.

| Gesture | Action |
|---|---|
| Point at the terrain, then pinch and hold for half a second | Grow a new terrain |
| Keep holding for two seconds | Remove the terrain and choose another surface |
| Point at the panel and pinch | Press a button, or drag a slider |
| Point at the bar below the panel or at its title, then pinch and drag | Move the panel. Stretch out your arm to push it away, or pull it in to bring it closer |

Short hints in front of you say what to do next, until you point at a surface. Labels beside the pointer then show how large the terrain would be, whether there is too little room, and what holding on will do.

The panel starts out to the right of the terrain and follows you. Once you have moved it, it stays there and only turns to face you, until you choose another surface.

Only the hand that points closest to where you look is used, so the other one can rest.

### Pool and snooker tables

The terrain covers the whole table, up to the outside of the rails, and stands on top of them. Nothing needs to be turned on for this: the app recognizes a table by the raised rails all around it. Wherever you point at it, you get all of the table.

The headset has to see the outside of all four rails first. Walk around the table until its outline is one rectangle around the rails. Before that, the outline may only follow the cloth, or be some centimetres off.

This has only been tried in simulated rooms so far, not on a real table.

### Recording a room

To find out why a surface isn't detected well, record the headset's mesh of the room and look at it on a PC. This needs a debug build, and is off until you make a folder for it:

```powershell
& $adb shell run-as com.traagen.xrterraindemo mkdir -p files/recordings
```

From then on, the app saves the room every three seconds while you choose a surface, without needing the PC. Each time you choose one, there is a new file, of a few megabytes. The recordings show the shape of the room and of everyone in it, but no images. To fetch and look at them, and then delete them and stop recording:

```powershell
cmd /c "$adb exec-out run-as com.traagen.xrterraindemo tar c -C files recordings > recordings.tar"
tar xf recordings.tar
.\windows\run.bat test                                                    # also builds the program below
.\windows\build\SurfaceTests.exe (Get-Item recordings\*.xrm).FullName   # draws each as an .svg file beside it
& $adb shell run-as com.traagen.xrterraindemo rm -r files/recordings
```

### Troubleshooting

Read the app's log with:

```powershell
& $adb logcat -v time -s XRTerrain:V
```

To compare the two ways of hiding the terrain behind real objects, `& $adb shell setprop debug.xrterrain.occlusion mesh` uses only the room mesh, and `both` adds the live depth sensor again.

## Progress

While a terrain grows, the top right of the panel shows what is happening and how far along it is: growing, adding landmarks, the ice age, or rain. After that it shows the size of the terrain.

## Drawing speed

The top of the panel's first page shows how the drawing is doing, averaged over half a second:

- frames per second, and the time from one frame to the next. Both are held to the refresh rate of the display
- the time that the GPU works on each frame, which shows how much room is left
- the number of triangles in each frame, with the terrain, the panel, and on the headset also the room mesh and your hands. The headset draws them once for each eye, but they are only counted once

## Undo

**Undo**, on every page of the panel, takes back the last change: a new terrain, a setting, or a press of **Defaults**. Press it again to go further back, up to 100 changes. The terrain grows again, exactly as it was. On the headset this also works after you choose another surface, which puts the earlier terrain on the new one.

## Generator settings

Choose a generator from the list at the top of the **Generator** page. Each has its own settings, and **Defaults** resets what the page shows, and leaves those of the other generators alone.

| Setting | Generator | What it does |
|---|---|---|
| Steps | Faults | How many rounds of faults are added up |
| Fault levels | Faults | How many times each round splits the ground |
| Fine detail | Faults | How strong the smaller faults are |
| Fault angle | Faults | How far faults stray from a right angle |
| Smoothing | Faults | How much every step is smoothed |
| Pink filter | Noise | Higher values weaken short waves, for smoother hills |
| Hill size | Noise | Size of the largest hills |
| Wide valleys | Noise | Higher values widen the valleys and sharpen the peaks |
| Range size | Ridged noise | Distance between the mountain ranges |
| Sharp crests | Ridged noise | Low values round off the crests |
| Roughness | Ridged noise | How strong the smaller ridges are |
| Bending | Ridged noise | How much the ranges wind |
| Wide valleys | Ridged noise | As for noise |
| Uplift | Rivers | How fast the mountains rise. Slopes that get too steep slide, which limits their height |
| River strength | Rivers | How fast rivers cut down. Strong rivers leave lower, smoother land |
| Valley width | Rivers | How far large rivers wear away their banks |
| Uneven rock | Rivers | How much harder some of the rock is, which rivers take longer to cut |
| Steepest slope | Rivers | How steep slopes can get before they slide |
| Age | Rivers | How long the mountains rise. Young ones still have uncut plateaus |
| Summits | Space colonization | How many places ridges grow from. Ridges from different summits never meet, so there is a valley between them |
| Ridge spacing | Space colonization | Distance between the main ridges |
| Smaller spurs | Space colonization | How many times smaller ridges fill the space between the others |
| Covered land | Space colonization | How much of the land gets mountains |
| Winding | Space colonization | How much the ridges bend |
| Slopes | Space colonization | How steep the sides of the ridges are |
| Sand | Dunes | How much there is. A little makes separate crescents on bare ground, and more makes long ridges |
| Wind direction | Dunes | Where the wind blows to. 0° is to the right, and 90° to the back |
| Wind swings by | Dunes | How far the wind turns to either side now and then. Large values make long dunes along the wind |
| Age | Dunes | How long the dunes grow before they only move. Older ones are larger |
| Wind speed | Dunes | How fast the dunes grow and move |
| When grown | Dunes | Whether the wind keeps blowing. The dunes keep moving then, which also keeps the processor busy |
| Border width | All | How wide the strip is where the ground comes down to the border. High ground needs more room than low ground, and gets it |
| Erosion | All but dunes | How much rain falls once the terrain has its shape, and after any glaciers. Rivers and space colonization get less of it, because it would fill their valleys |
| Growth speed | All but dunes | Steps for each frame |

Settings that need the terrain to grow again take effect when you let go of the slider, such as most of those for faults, rivers, space colonization and dunes. The others change it as you drag.

## Landmark settings

There are no volcanoes or craters at first. Add them from the **Landmarks** page of the panel. They appear one after another once the terrain has its shape, before any glaciers and rain. Dunes don't get any.

| Setting | What it does |
|---|---|
| Volcanoes | How many there are. The first is the largest |
| Volcano size | How wide and high they are |
| Lava flows | How much lava runs down. It follows the ground, piles up where that is flat, and hardens as it cools |
| Lava glow | How much of the lava still glows. At 0 it is all dark rock |
| Craters | How many impacts there are |
| Crater size | How large they are. The largest have a small peak in the middle |

## Glacier settings

Glaciers are off at first. Turn them on from the **Glaciers** page of the panel. The ice age starts once the terrain has its shape, and usually takes a few seconds on a PC. It works with every generator except the dunes.

| Setting | What it does |
|---|---|
| Glaciers | Turns the ice age on or off. Turning it off brings back the terrain from before |
| At the end | Whether the ice melts, or stays at its largest |
| Snow line | How high snow lasts all year at the coldest time. Lower values make larger glaciers |
| Ice age length | How long the cold lasts. Longer ones carve deeper, and take longer to calculate |
| Plucking | How much rock the ice tears from its bed, mostly from ledges and steep steps |
| Grinding | How much the ice scours its bed, mostly where it moves fast |
| Sliding | How easily the ice slides over its bed. Both kinds of erosion need it to slide |
| Moraines | How much of the carved rock stays on the terrain. The ice carries it along and leaves it where it melts, and meltwater takes the rest |
| Outwash gravel | How much gravel the meltwater spreads over the valleys below the ice. The finer rock leaves with the rivers. At 0 there are no rivers, and moraines stay whole |

The model treats the terrain as a mountain range 15 km across. Real ice ages take many thousands of years, so erosion runs faster than in reality compared with the ice. Hollows stop getting deeper about 200 m (about 1 cm on a table 80 cm deep) below their outlet, because water can't wash the rock out of deeper ones. iSOSIA only covers how the ice flows; the snow, rockfall, moraines and rivers are simpler additions.

## Project layout

| Path | Contents |
|---|---|
| `app/src/main/cpp` | The headset app, and the code that both versions share |
| `app/src/main/cpp/shaders` | GLSL shaders, which both builds compile |
| `app/src/main/assets` | The font, and the materials for the headset (ASTC) |
| `windows` | The Windows app, its build files and its materials (BC7) |
| `tests` | Checks that a terrain depends on nothing but its size, seed and settings, for every generator, and that surfaces are found in simulated rooms, such as one with a pool table |
| `tools/pack_materials.py` | Makes the material files from the original scans |

The terrain is in `Terrain`, `SpectralNoise`, `RidgedNoise`, `RiverErosion`, `RidgeGrowth`, `SandDunes`, `Landmarks`, `GlacialErosion`, `IceFlow`, `Erosion` and `TerrainLighting`. `GrowingTerrain` runs all of these in the background, a step for each frame. The drawing is in `TerrainRenderer`, and the control panel is in `Hud`.

`SurfaceFinder` finds the surfaces in the headset's mesh of the room, and `RailedTable` recognizes tables with rails among them. `SurfaceTests` tries both in rooms that `SimulatedRoom` makes up. A virtual headset walks around in those, with noise, blur and gaps in what it sees. `SurfaceTests.exe --pictures folder` draws them all.

To add a generator, give it a group in `GeneratorSettings` and a `Method`, handle that in the `switch`es and `advance` of `Terrain`, and add its name and sliders to `Hud`. `tests` has a list of generators too.

New files go into `sources.cmake` if both versions use them, and otherwise into the `CMakeLists.txt` of one.

You only need `tools/pack_materials.py` to change the materials. The start of the script explains how to use it.

## Credits

- Terrain materials from [Poly Haven](https://polyhaven.com) (CC0): Rocky Terrain 02, Aerial Ground Rock, Rock Face 03, Gray Rocks, Snow 02 and Dense Sand
- Glaciers based on iSOSIA, from [spm](https://github.com/annvrowan/isosia.py) by David L. Egholm, Ann V. Rowan and contributors (MIT), and described in Egholm et al. (2011), [Modeling the flow of glaciers in steep terrains](https://doi.org/10.1029/2010JF001900)
- River erosion after Braun and Willett (2013), [A very efficient O(n), implicit and parallel method to solve the stream power equation](https://doi.org/10.1016/j.geomorph.2012.10.008)
- Ridges based on Runions, Lane and Prusinkiewicz (2007), [Modeling Trees with a Space Colonization Algorithm](https://algorithmicbotany.org/papers/colonization.egwnp2007.html), which is adapted here to make heights
- Dunes after Werner (1995), [Eolian dunes: Computer simulations and attractor interpretation](https://doi.org/10.1130/0091-7613(1995)023%3C1107:EDCSAA%3E2.3.CO;2)
- [PocketFFT](https://github.com/mreineck/pocketfft) (BSD 3-Clause)
- [stb_truetype](https://github.com/nothings/stb) (public domain or MIT)
- [Roboto](https://github.com/googlefonts/roboto) font (Apache 2.0)
- [OpenXR loader](https://github.com/KhronosGroup/OpenXR-SDK-Source) (Apache 2.0)

## License

The code is under the [MIT license](LICENSE). What comes from others keeps its own license, as listed under Credits. Those texts are in `app/src/main/cpp/third_party`, some of them inside the source files there.
