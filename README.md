# openStudio

*openStudio does not provide anything, it doesnt provide sounds, it doesnt provide samples, it doesnt provide FX, it just gives you a minimal audio workstation in which YOU bring your tools.*

<img width="639" height="376" alt="image" src="https://github.com/user-attachments/assets/796fda88-5b62-4a69-900c-075753f128aa" />



## Dependencies

- x11 (for VST3 integration)
- webkit2gtk-4.1
- miniaudio
- vst3c
- webview  
- cmake (for compilation purposes)
- cmake dependencies
- DM Sans font (Google Fonts)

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


2) Name Conflict:
I've come to the realization that this name is currently being used for another project so i'll probably change it whenever I come up with a better one

3) Poor Code Organization:
I'm still studying C, gimme a break lmao


4) VST3 Automations:
   Automations are indeed in the software but they dont work with VST3s yet.
   Complicated Fix

5) Not Enough FX lines on mixer channels:
   Easy fix

6) Drag and Drop Samples From the OS doesnt work:
   Difficult Fix

# Reccomended VST3s

  - Serum 2
  - ZL Equalizer 2
  - SurgeXT
  - SurgeFX
