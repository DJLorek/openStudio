# openStudio

*openStudio does not provide anything, it doesnt provide sounds, it doesnt provide samples, it doesnt provide FX, it just gives you a minimal audio workstation in which YOU bring your tools.*

<img width="639" height="376" alt="image" src="https://github.com/user-attachments/assets/796fda88-5b62-4a69-900c-075753f128aa" />



## Dependencies

- x11
- webkit2gtk-4.1
- cmake (if you need to compile it)
- other dependencies that cmake will autodownload if you compile the repo directly

## About this project
Hi! 
I'm DJ Lorek, an Italian Dance Music Producer and DJ.

As an experienced music producer it often had occurred to me that my main 
computer had broke down, leaving me without the option to make music with my main software.

Maybe you lived it too...

Maybe you had a backup device to use in these unpleasent situations and it occurred that the device had a Linux distro mounted on it.

You'd spend countless hours in search for a decent DAW that, could at least work as intended or, had a familiar workflow, but you'd never find one.
Today this process stops, today we build our tools and today we have openStudio.

openStudio is substantially a big pot of things but for the most part is WebApp that has its UI written in html and css, with a js script that changes the page and communicates with the C backend.

The C backend is used to speak to the OS, talk to the audio drivers and make vst3s work with the program.
Without it openStudio would just be a nice midi editor with LOTS, and i say, LOTS of useless interfaces.

Im the only one working on it, so the development will inevitably be slow, but at least there will be a day in which any backup device could be used for making music with a good workflow.

Important mention, the writing of this DAW is AI Assisted.

### Piano Roll
<img width="320" height="180" alt="image" src="https://github.com/user-attachments/assets/8c8a80fa-61c3-486b-ad0a-88b88ce9e8b9" />


### VST3 Testing

<img width="320" height="180" alt="image" src="https://github.com/user-attachments/assets/408e9504-f391-4a23-afb8-81f2da5590ec" />


<img width="320" height="180" alt="image" src="https://github.com/user-attachments/assets/500e4705-9efc-401a-9bc5-e6cbc2ec5454" />



### Internal Mixer
<img width="320" height="180" alt="image" src="https://github.com/user-attachments/assets/ef768bc0-54af-4cf9-8b3a-788a0f6cb943" />


### Known Issues

1) Internal Window Manager: openStudio has been using a internal window manager (js + HTML + css) since i've opened this repository however, while this probably simplifies ui and backend communication, it slows down the software a bit too much.
I'll probably switch to the more standard and stable option which is using x11 or Wayland.

NOTE TO SELF: I was testing it in distrobox because steamdeck compiling is a little bit broken, this solution doesnt use enough memory.
If you execute the program directly on the distro of choice then it seems to run a lot better.


3) Name Conflict:
I've come to the realization that this name is currently being used for another project so i'll probably change it whenever I come up with a better one

4) Poor Code Organization:
I'm still studying C, gimme a break lmao


5) VST3 Automations:
   Automations are indeed in the software but they dont work with VST3s yet.
   Complicated Fix

6) Not Enough FX lines on mixer channels:
   Easy fix

7) Drag and Drop Samples From the OS doesnt work:
   Difficult Fix

### Reccomended VST3s

  - Serum 2
  - ZL Equalizer 2
  - SurgeXT
  - SurgeFX

# Compilation

The Release build is already compiled, however if you clone the repo you can just do this:

You may need to download webkit2gtk-4.1:

pacman -S webkit2gtk-4.1 (Arch based systems)
NOTE:
if you work on SteamOS you may need to disable read-only filesystem through the terminal, regenerate pacman arch-holo keys and then you may apply the command

dnf install webkit2gtk4.1-devel for (Fedora based systems)

apt install libwebkit2gtk-4.1-dev (Debian based systems)

When you've got the library you can finally compile the software
You'll need cmake:

pacman -S cmake (Arch based systems)

dnf install cmake (Fedora based systems)

apt install cmake (Debian based systems)

To compile the software you need to build it.

Open a terminal window in the folder where you clone the repo and then do:

cmake -B build (the argument "build" creates a new folder called build)
it will create the necessary files to finalize the compilation

cmake --build build -j4 (Needed to actually get an executable)

If the folder ~/build doesnt have all the files of the parent folder then you need to move them in there

cd build

chmod +x daw (enables the execution of the file)

Then you may open the program with the command ./daw "$PWD/ui.html" ,and if you want you can create a start.sh file with the command in it to automate the command.

## Automating the startup

pacman -S nano 
(for Arch based distros)
(this command isnt necessary if you already have nano or another text editor)

dnf install nano
(for Fedora based systems)

apt install nano
(for Debian based systems)


cd build

nano start.sh (opens and/or creates a file named start.sh)

./daw "$PWD/ui.html" (write the command in the text editor)

Ctrl+S (save)

Ctrl+X (close the editor)

chmod +x start.sh (enables the execution of the file)

chmod +x daw (enables the execution of the file)











