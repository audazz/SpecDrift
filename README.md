# SpecDrift v1.0.8

**Frequency-dependent spectral delay effect with real-time visualization**

<img src="pix.png" width="700"/>

## What It Does

SpecDrift applies different delay times to different frequencies, creating unique spectral smearing, pitch-shifting echoes, and barber-pole phasing effects. The envelope curve controls which frequencies get which delay amounts.

## Features

- **Spectral Processing**: FFT-based frequency-dependent delays (up to 2+ seconds)
- **Envelope Editor**: Interactive curve shapes delay distribution across spectrum
- **Waterfall Display**: Real-time visualization of processed output
- **Barberpole Phasing**: Continuously rising/falling pitch illusion
- **Feedback Control**: Creates evolving spectral patterns

## Controls

| Parameter | Range | Function |
|-----------|-------|----------|
| **minf** | 0-1 | Minimum delay time (low frequencies) |
| **maxf** | 0-1 | Maximum delay time (high frequencies) |
| **feedback** | -1 to +1 | Delay feedback amount (negative = inverted) |
| **pow** | -8 to +8 | Frequency curve warping |
| **barberate** | -1 to +1 | Barber-pole phase rotation speed |
| **dry** | 0-0.5 | Dry signal mix |

## Envelope Editor

- **Shift+Click**: Add control points
- **Drag**: Move control points
- **Right-Click**: Delete points (except endpoints)
- Yellow dots = control points
- Cyan curve = delay distribution

The envelope maps frequency (X-axis) to delay time (Y-axis). Linear diagonal = equal delays. Curves create spectral drift patterns.

## Quick Start

1. **Load audio** through the plugin
2. **Set maxf to 0.5-0.8** for noticeable delays
3. **Adjust envelope curve** to shape the effect
4. **Add feedback (0.3-0.5)** for repeating echoes
5. **Watch the waterfall** to see spectral drift in action

## Technical Specs

- **FFT Size**: 512 points
- **Overlap**: 87.5% (8x)
- **Delay Buffer**: 2048 groups (~2.7 seconds max)
- **Window**: Hann
- **Sample Rate**: 48kHz nominal

## MIDI Debug Output

The plugin outputs MIDI notes for debugging:
- **Note 60**: Processing active (every 100 blocks)
- **Note 62**: Output level (velocity = amplitude)

## Tips

- Start with **maxf=0.5, feedback=0.3** for classic spectral delays
- Use **steep envelope curves** for dramatic frequency separation
- **Negative feedback** creates inverted, hollow tones
- **Barberate** creates continuously evolving textures
- Works great on: pads, vocals, drums, ambient textures

## Building

JUCE PiP format - open with:
- Projucer → Open PiP
- Or compile directly with PIPAudioPluginDemo

## Version History

- **1.0.8**: Waterfall shows processed output, ultra-visible envelope
- **1.0.7**: MIDI debug output, version display on GUI
- **1.0.6**: Fixed normalization (4.0 COLA factor)
- **1.0.5**: Debug version
- **1.0.4**: Fixed Hermitian symmetry, thread safety
- **1.0.0**: Initial release

## Credits

Algorithm: Original  hiirofox
SpecDrift  concept
Implementation: JUCE 8.0 / C++17
