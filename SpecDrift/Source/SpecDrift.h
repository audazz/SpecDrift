/*
  BEGIN_JUCE_PIP_METADATA

  name:             SpecDrift
  version:          1.0.8
  vendor:           YourCompany
  website:          https://yourcompany.com
  description:      Spectral Drift - Frequency-dependent delay with feedback

  dependencies:     juce_audio_basics, juce_audio_devices, juce_audio_formats,
                    juce_audio_plugin_client, juce_audio_processors,
                    juce_audio_utils, juce_core, juce_data_structures,
                    juce_events, juce_graphics, juce_gui_basics, juce_gui_extra,
                    juce_dsp
  exporters:        xcode_mac, vs2022, linux_make

  moduleFlags:      JUCE_STRICT_REFCOUNTEDPOINTER=1

  type:             AudioProcessor
  mainClass:        SpecDriftAudioProcessor

  useLocalCopy:     1

  END_JUCE_PIP_METADATA
*/

#pragma once
#include <JuceHeader.h>
#include <complex>
#include <cmath>
#include <deque>

//==============================================================================
// FFT Implementation - Simple wrapper for JUCE's FFT
//==============================================================================
inline void fft_f32(std::vector<float>& re, std::vector<float>& im, int n, int sign)
{
    int order = (int)std::log2(n);
    static thread_local std::unique_ptr<juce::dsp::FFT> fftInstance;
    static thread_local int lastOrder = -1;
    
    if (lastOrder != order)
    {
        fftInstance = std::make_unique<juce::dsp::FFT>(order);
        lastOrder = order;
    }
    
    // Create a temporary buffer in the format JUCE expects
    // JUCE wants data as pairs: [real0, imag0, real1, imag1, ...]
    std::vector<float> complexData(n * 2);
    
    for (int i = 0; i < n; ++i)
    {
        complexData[i * 2] = re[i];
        complexData[i * 2 + 1] = im[i];
    }
    
    // Reinterpret as Complex array
    auto* complexPtr = reinterpret_cast<juce::dsp::Complex<float>*>(complexData.data());
    
    // Perform the FFT
    if (sign == 1) // Forward transform
        fftInstance->perform(complexPtr, complexPtr, false);
    else // Inverse transform
        fftInstance->perform(complexPtr, complexPtr, true);
    
    // Copy back
    for (int i = 0; i < n; ++i)
    {
        re[i] = complexData[i * 2];
        im[i] = complexData[i * 2 + 1];
    }
}

//==============================================================================
// Envelope Function Class
//==============================================================================
class EnveFunc
{
public:
    struct Point
    {
        float x, y;
        Point(float x_ = 0, float y_ = 0) : x(x_), y(y_) {}
    };
    
private:
    std::vector<Point> points;
    
public:
    EnveFunc()
    {
        resetToDefault();
    }
    
    void resetToDefault()
    {
        points.clear();
        points.push_back(Point(0.0f, 0.0f));
        points.push_back(Point(1.0f, 1.0f));
    }
    
    float func(float x) const
    {
        if (points.size() < 2) return x;
        
        x = juce::jlimit(0.0f, 1.0f, x);
        
        for (size_t i = 0; i < points.size() - 1; ++i)
        {
            if (x >= points[i].x && x <= points[i + 1].x)
            {
                float t = (x - points[i].x) / (points[i + 1].x - points[i].x);
                return points[i].y + t * (points[i + 1].y - points[i].y);
            }
        }
        
        return points.back().y;
    }
    
    void addPoint(float x, float y)
    {
        x = juce::jlimit(0.0f, 1.0f, x);
        y = juce::jlimit(0.0f, 1.0f, y);
        
        for (size_t i = 0; i < points.size(); ++i)
        {
            if (std::abs(points[i].x - x) < 0.01f)
            {
                points[i].y = y;
                return;
            }
            if (points[i].x > x)
            {
                points.insert(points.begin() + i, Point(x, y));
                return;
            }
        }
        points.push_back(Point(x, y));
    }
    
    void removePoint(int index)
    {
        if (index > 0 && index < (int)points.size() - 1)
            points.erase(points.begin() + index);
    }
    
    int getNumPoints() const { return (int)points.size(); }
    Point getPoint(int index) const { return points[index]; }
    
    void setPoint(int index, float x, float y)
    {
        if (index >= 0 && index < (int)points.size())
        {
            if (index == 0) x = 0.0f;
            if (index == (int)points.size() - 1) x = 1.0f;
            points[index] = Point(x, y);
        }
    }
    
    std::unique_ptr<juce::XmlElement> saveToXml() const
    {
        auto xml = std::make_unique<juce::XmlElement>("EnvelopeData");
        xml->setAttribute("numPoints", (int)points.size());
        
        for (size_t i = 0; i < points.size(); ++i)
        {
            auto* pointXml = xml->createNewChildElement("Point");
            pointXml->setAttribute("x", points[i].x);
            pointXml->setAttribute("y", points[i].y);
        }
        
        return xml;
    }
    
    bool loadFromXml(const juce::XmlElement* xml)
    {
        if (xml == nullptr || !xml->hasTagName("EnvelopeData"))
            return false;
        
        points.clear();
        
        for (auto* pointXml : xml->getChildIterator())
        {
            if (pointXml->hasTagName("Point"))
            {
                float x = (float)pointXml->getDoubleAttribute("x", 0.0);
                float y = (float)pointXml->getDoubleAttribute("y", 0.0);
                points.push_back(Point(x, y));
            }
        }
        
        if (points.size() < 2)
        {
            resetToDefault();
            return false;
        }
        
        return true;
    }
};

//==============================================================================
// SpecWaterFall Class - Spectrogram Display
//==============================================================================
class SpecWaterFall
{
private:
    float pw = 0.0f;
    
    // FFT parameters
    static const int fftSize = 2048;
    static const int fftOrder = 11; // 2^11 = 2048
    std::vector<float> fftReal;
    std::vector<float> fftImag;
    std::vector<float> window;
    std::vector<float> inputBuffer;
    std::vector<float> magnitudeSpectrum;
    
    // Waterfall data storage
    std::deque<std::vector<float>> waterfallData;
    int maxWaterfallLines = 1024;
    juce::CriticalSection waterfallLock; // Thread safety
    
    int inputBufferPos = 0;
    
    // Initialize window function (Hann window)
    void initWindow()
    {
        window.resize(fftSize);
        for (int i = 0; i < fftSize; ++i)
        {
            window[i] = 0.5f * (1.0f - std::cos(2.0f * juce::MathConstants<float>::pi * i / (fftSize - 1)));
        }
    }
    
    // Frequency stretching function
    float stretchFrequency(float x) const
    {
        if (std::abs(pw) > 0.001f)
        {
            return (std::exp(x * pw) - 1.0f) / (std::exp(pw) - 1.0f);
        }
        return x;
    }
    
    // Perform FFT and calculate magnitude spectrum
    void performFFT()
    {
        // Apply window function
        for (int i = 0; i < fftSize; ++i)
        {
            fftReal[i] = inputBuffer[i] * window[i];
            fftImag[i] = 0.0f;
        }
        
        // Perform FFT
        fft_f32(fftReal, fftImag, fftSize, 1);
        
        // Calculate   spectrum (only first half, as FFT result is symmetric)
        magnitudeSpectrum.resize(fftSize / 2);
        for (int i = 0; i < fftSize / 2; ++i)
        {
            float magnitude = std::sqrt(fftReal[i] * fftReal[i] + fftImag[i] * fftImag[i]);
            // Convert to dB
            magnitudeSpectrum[i] = 20.0f * std::log10(magnitude + 1e-10f);
        }
        
        // Apply frequency stretching
        if (std::abs(pw) > 0.001f)
        {
            std::vector<float> stretchedSpectrum(fftSize / 2);
            for (int i = 0; i < fftSize / 2; ++i)
            {
                float normalizedFreq = (float)i / (fftSize / 2 - 1);
                float stretchedFreq = stretchFrequency(normalizedFreq);
                
                // Linear interpolation
                float srcIndex = stretchedFreq * (fftSize / 2 - 1);
                int idx0 = (int)srcIndex;
                int idx1 = std::min(idx0 + 1, fftSize / 2 - 1);
                float frac = srcIndex - idx0;
                
                stretchedSpectrum[i] = magnitudeSpectrum[idx0] * (1.0f - frac) +
                                      magnitudeSpectrum[idx1] * frac;
            }
            magnitudeSpectrum = std::move(stretchedSpectrum);
        }
        
        // Normalize range with better scaling for visualization
        for (auto& val : magnitudeSpectrum)
        {
            val += 80.0f;  // Increased from 60 for better sensitivity
            val /= 80.0f;
            val = juce::jlimit(0.0f, 1.0f, val);
        }
        
        // Add to waterfall data with thread safety
        {
            const juce::ScopedLock sl(waterfallLock);
            waterfallData.push_back(magnitudeSpectrum);
            
            // Limit waterfall data size
            while (waterfallData.size() > (size_t)maxWaterfallLines)
            {
                waterfallData.pop_front();
            }
        }
    }
    
public:
    SpecWaterFall()
    {
        fftReal.resize(fftSize);
        fftImag.resize(fftSize);
        inputBuffer.resize(fftSize);
        initWindow();
    }
    
    void SetPow(float newPw)
    {
        pw = newPw;
    }
    
    void ProcessBlockIn(const float* in, int numSamples)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            inputBuffer[inputBufferPos] = in[i];
            inputBufferPos++;
            
            if (inputBufferPos >= fftSize)
            {
                performFFT();
                inputBufferPos = 0;
            }
        }
    }
    
    // Get waterfall data with thread safety
    std::deque<std::vector<float>> getWaterfallDataCopy() const
    {
        const juce::ScopedLock sl(waterfallLock);
        return waterfallData;
    }
    
    const std::deque<std::vector<float>>& getWaterfallData() const
    {
        return waterfallData;
    }
    
    // Get spectrum resolution
    int getSpectrumSize() const
    {
        return fftSize / 2;
    }
    
    // Set maximum waterfall lines
    void setMaxWaterfallLines(int maxLines)
    {
        maxWaterfallLines = maxLines;
    }
};

//==============================================================================
// FastSin Class
//==============================================================================
class FastSin
{
private:
    constexpr static int table_size = 65536;
    float cos_table[table_size];
    
public:
    FastSin()
    {
        for (int i = 0; i < table_size; ++i)
        {
            cos_table[i] = std::cos((float)i / table_size * 2.0f * juce::MathConstants<float>::pi);
        }
    }
    
    inline float fast_cos(float x)
    {
        x /= 2.0f * juce::MathConstants<float>::pi;
        x -= std::floor(x);
        x = x * table_size;
        return cos_table[(unsigned short)x];
    }
    
    inline float fast_sin(float x)
    {
        return fast_cos(x - juce::MathConstants<float>::pi * 0.5f);
    }
};

//==============================================================================
// SpecDrift2 Class
//==============================================================================
class SpecDrift2
{
public:
    constexpr static int FFTLen = 512;
    constexpr static int NumGroups = 2048;
    
private:
    int windowSize = FFTLen / 1;
    int hopSize = FFTLen / 8;
    
    float window[FFTLen];
    
    void UpdateWindow()
    {
        for (int i = 0; i < windowSize; ++i)
        {
            window[i] = 0.5f - 0.5f * std::cos((float)i / windowSize * 2.0f * juce::MathConstants<float>::pi);
        }
        for (int i = windowSize; i < FFTLen; ++i)
        {
            window[i] = 0.0f;
        }
    }
    
    float inbuf[FFTLen] = { 0 };
    float outbuf[FFTLen] = { 0 };
    int pos = 0, pos_hop = hopSize;
    
    std::vector<float> inre, inim;
    std::vector<float> outre, outim;
    
    float ldelay = 0, rdelay = 0, t0 = 0, fb = 0, pw = 0;
    FastSin fs;
    
    EnveFunc* ef = nullptr;
    
public:
    SpecDrift2(EnveFunc* envefunc)
    {
        UpdateWindow();
        inre.resize(FFTLen, 0);
        inim.resize(FFTLen, 0);
        outre.resize(FFTLen);
        outim.resize(FFTLen);
        
        this->ef = envefunc;
        
        std::memset(outbuf, 0, sizeof(float) * FFTLen);
        std::memset(inbuf, 0, sizeof(float) * FFTLen);
    }
    
    void ProcessBlock(const float* in, float* out, int numSamples)
    {
        // For 87.5% overlap (hopSize = FFTLen/8) with Hann window
        // The proper COLA normalization is approximately 4.0
        float normv = 1.5f;
        // float normv = 2.0f / (float)FFTLen; // Adjusted for 75% overlap
        for (int i = 0; i < numSamples; ++i)
        {
            inbuf[pos] = in[i];
            
            float outv = outbuf[pos];
            outbuf[pos] = 0;
            
            out[i] = outv * normv;
            
            pos = (pos + 1) % FFTLen;
            pos_hop++;
            if (pos_hop >= hopSize)
            {
                pos_hop = 0;
                int start = pos;
                for (int j = 0; j < windowSize; ++j)
                {
                    inre[j] = inbuf[(start + j) % FFTLen] * window[j];
                    inim[j] = 0;
                }
                for (int j = windowSize; j < FFTLen; ++j)
                {
                    inre[j] = 0;
                    inim[j] = 0;
                }
                
                fft_f32(inre, inim, FFTLen, 1);
                
                ProcessSTFT(inre, inim, outre, outim, FFTLen / 2, hopSize);
                
                // Reconstruct Hermitian symmetry for inverse FFT
                // For real signals: Re[N-k] = Re[k], Im[N-k] = -Im[k]
                outre[0] = outre[0]; // DC component
                outim[0] = 0.0f;     // DC imaginary must be 0
                for (int j = 1; j < FFTLen / 2; ++j)
                {
                    outre[FFTLen - j] = outre[j];
                    outim[FFTLen - j] = -outim[j];
                }
                // Nyquist component
                if (FFTLen / 2 < FFTLen)
                {
                    outim[FFTLen / 2] = 0.0f; // Nyquist imaginary must be 0
                }
                
                fft_f32(outre, outim, FFTLen, -1);
                for (int j = 0; j < windowSize; ++j)
                {
                    outbuf[(start + j) % FFTLen] += outre[j] * window[j];
                }
            }
        }
    }
    
    float delayre[NumGroups][FFTLen] = { 0 };
    float delayim[NumGroups][FFTLen] = { 0 };
    int dlypos = 0;
    float barber_t = 0;
    float dry = 0;
    
    void ProcessSTFT(std::vector<float>& inre, std::vector<float>& inim,
                     std::vector<float>& outre, std::vector<float>& outim,
                     int numBins, int hopSize)
    {
        // Keep DC component
        outre[0] = inre[0];
        outim[0] = 0;
        
        for (int i = 1; i < numBins; ++i)
        {
            float x = (float)i / numBins;
            if (std::abs(pw) > 0.001f) x = (std::exp(x * pw) - 1.0f) / (std::exp(pw) - 1.0f);
            float t1 = ldelay + (rdelay - ldelay) * ef->func(x);
            int inGroup = (int)(t1 / hopSize);
            float t = t1 - inGroup * hopSize;
            
            float phase = 2.0f * juce::MathConstants<float>::pi * t * i / FFTLen;
            phase += 2.0f * juce::MathConstants<float>::pi * barber_t;
            
            float lastre = delayre[dlypos][i];
            float lastim = delayim[dlypos][i];
            delayre[dlypos][i] = 0;
            delayim[dlypos][i] = 0;
            
            // Always process, even if inGroup is small
            if (inGroup >= 1 && inGroup < NumGroups)
            {
                int pos = (dlypos + inGroup) % NumGroups;
                
                float mulre = fs.fast_cos(phase);
                float mulim = fs.fast_sin(phase);
                
                float are = inre[i] + lastre * fb;
                float aim = inim[i] + lastim * fb;
                float re = are * mulre - aim * mulim;
                float im = are * mulim + aim * mulre;
                delayre[pos][i] = re;
                delayim[pos][i] = im;
                
                // Mix delayed output with dry signal
                outre[i] = lastre * 0.7f + inre[i] * 0.3f;
                outim[i] = lastim * 0.7f + inim[i] * 0.3f;
            }
            else if (inGroup >= NumGroups)
            {
                // Delay too long - just pass through
                outre[i] = inre[i];
                outim[i] = inim[i];
            }
            else
            {
                // inGroup < 1 - use direct filtering
                std::complex<float> zn{ fs.fast_cos(phase), fs.fast_sin(phase) };
                auto h = zn / (std::complex<float>(1.0f, 0.0f) - zn * fb);
                std::complex<float> x{ inre[i], inim[i] };
                auto y = x * h;
                
                outre[i] = y.real();
                outim[i] = y.imag();
            }
            
            // Add dry mix controlled by 'dry' parameter
            outre[i] += inre[i] * dry;
            outim[i] += inim[i] * dry;
        }
        dlypos++;
        if (dlypos >= NumGroups) dlypos = 0;
    }
    
    void SetDelay(float ldelay, float rdelay, float t0, float fb, float pw, float bbr, float dry)
    {
        this->ldelay = ldelay * hopSize * NumGroups;
        this->rdelay = rdelay * hopSize * NumGroups;
        this->t0 = t0 * hopSize;
        this->fb = fb;
        this->pw = pw;
        this->barber_t += bbr;
        while (barber_t > 1.0f) barber_t -= 1.0f;
        while (barber_t < 0.0f) barber_t += 1.0f;
        this->dry = dry;
    }
};

//==============================================================================
// Spectrogram Waveform Component
//==============================================================================
class SpectrogramWaveform : public juce::Component, private juce::Timer
{
public:
    SpectrogramWaveform()
    {
        setOpaque(true);
        startTimerHz(30);
        image = juce::Image(juce::Image::RGB, 512, 256, true);
    }
    
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black);
        g.drawImage(image, getLocalBounds().toFloat());
    }
    
    void ProcessBlockIn(const float* data, int numSamples)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            buffer[bufferPos++] = data[i];
            if (bufferPos >= fftSize)
            {
                bufferPos = 0;
                updateSpectrum();
            }
        }
    }
    
private:
    static constexpr int fftSize = 512;
    static constexpr int fftOrder = 9;
    
    juce::dsp::FFT fft{fftOrder};
    juce::dsp::WindowingFunction<float> window{fftSize, juce::dsp::WindowingFunction<float>::hann};
    
    float buffer[fftSize * 2] = {0};
    int bufferPos = 0;
    
    juce::Image image;
    
    void updateSpectrum()
    {
        window.multiplyWithWindowingTable(buffer, fftSize);
        fft.performFrequencyOnlyForwardTransform(buffer);
        
        image.moveImageSection(0, 0, 1, 0, image.getWidth() - 1, image.getHeight());
        
        for (int y = 0; y < image.getHeight(); ++y)
        {
            float freq = (float)y / image.getHeight();
            int binIndex = (int)(freq * (fftSize / 2));
            float mag = buffer[binIndex];
            mag = juce::jmap(juce::jlimit(0.0f, 1.0f, mag * 0.1f), 0.0f, 1.0f, 0.0f, 1.0f);
            
            uint8 brightness = (uint8)(mag * 255);
            juce::Colour color = juce::Colour(brightness, brightness, brightness);
            
            image.setPixelAt(image.getWidth() - 1, image.getHeight() - 1 - y, color);
        }
        
        repaint();
    }
    
    void timerCallback() override
    {
        repaint();
    }
};

//==============================================================================
// SpecWaterFallUI Component
//==============================================================================
class SpecWaterFallUI : public juce::Component, private juce::Timer
{
private:
    float speed = 3.0f;
    SpecWaterFall& swf;
    
    // Image buffer for rendering
    juce::Image waterfallImage;
    int imageHeight = 512;
    float scrollOffset = 0.0f;
    float maxColorV = 100.0f; // Increased from 100 for brighter display
    
    // Color mapping: from black to white
    juce::Colour getColourForMagnitude(float magnitude) const
    {
        /*magnitude = juce::jlimit(0.0f, 1.0f, magnitude);
            
            // Jet-style colormap (blue->cyan->green->yellow->red)
            if (magnitude < 0.25f)
                return juce::Colour::fromHSV(0.67f, 1.0f, magnitude * 4.0f, 1.0f); // Blue
            else if (magnitude < 0.5f)
                return juce::Colour::fromHSV(0.5f, 1.0f, 1.0f, 1.0f); // Cyan->Green
            else if (magnitude < 0.75f)
                return juce::Colour::fromHSV(0.17f, 1.0f, 1.0f, 1.0f); // Yellow
            else
                return juce::Colour::fromHSV(0.0f, 1.0f, 1.0f, 1.0f); // Red
        
        */
         magnitude = juce::jlimit(0.0f, 1.0f, magnitude);
             
             // Green gradient (black to bright green)
             return juce::Colour::fromHSV(0.33f, 1.0f, magnitude, 1.0f);
         
    }
    
    void updateWaterfallImage()
    {
        const auto waterfallData = swf.getWaterfallDataCopy();
        if (waterfallData.empty())
            return;
        
        int spectrumSize = swf.getSpectrumSize();
        int dataLines = (int)waterfallData.size();
        
        // Ensure image size is correct
        int currentWidth = getWidth();
        if (currentWidth <= 0) currentWidth = 512;
        
        if (waterfallImage.getWidth() != currentWidth ||
            waterfallImage.getHeight() != imageHeight)
        {
            waterfallImage = juce::Image(juce::Image::RGB, currentWidth, imageHeight, true);
        }
        
        // Add new spectrum data to top of image, scroll existing data down
        if (dataLines > 0)
        {
            // Create temporary image to hold current content
            juce::Image tempImage = waterfallImage.createCopy();
            
            // Use Graphics to perform image scrolling
            {
                juce::Graphics g(waterfallImage);
                // Clear original image
                g.fillAll(juce::Colours::black);
                // Draw temporary image shifted down
                g.drawImageAt(tempImage, 0, (int)speed);
            } // Graphics object is destroyed here, releasing image access
            
            // Now safe to perform pixel operations
            // Draw new spectrum line at top
            const auto& spectrum = waterfallData.back(); // Use newest spectrum data
            
            for (int y = 0; y < (int)speed && y < imageHeight; ++y)
            {
                for (int x = 0; x < currentWidth; ++x)
                {
                    // Map x coordinate to spectrum index
                    float specIndex = ((float)x / currentWidth) * (spectrumSize - 1);
                    int idx0 = (int)specIndex;
                    int idx1 = juce::jlimit(0, spectrumSize - 1, idx0 + 1);
                    float frac = specIndex - idx0;
                    
                    // Linear interpolation to get magnitude value
                    float magnitude = spectrum[idx0] * (1.0f - frac) + spectrum[idx1] * frac;
                    
                    juce::Colour pixelColour = getColourForMagnitude(magnitude);
                    waterfallImage.setPixelAt(x, y, pixelColour);
                }
            }
        }
    }
    
    void timerCallback() override
    {
        updateWaterfallImage();
        repaint();
    }
    
public:
    SpecWaterFallUI(SpecWaterFall& swfRef) : swf(swfRef)
    {
        // Start timer at 30fps
        startTimerHz(30);
    }
    
    ~SpecWaterFallUI()
    {
        stopTimer();
    }
    
    void paint(juce::Graphics& g) override
    {
        // Fill background with black
        g.fillAll(juce::Colours::black);
        
        // Draw waterfall
        if (waterfallImage.isValid())
        {
            g.drawImageAt(waterfallImage, 0, 0);
        }
    }
    
    void resized() override
    {
        // When component size changes, recreate image
        imageHeight = getHeight();
        if (imageHeight <= 0) imageHeight = 512;
        
        waterfallImage = juce::Image(juce::Image::RGB, getWidth(), imageHeight, true);
        waterfallImage.clear(waterfallImage.getBounds(), juce::Colours::black);
    }
    
    // Set scroll speed
    void setSpeed(float newSpeed)
    {
        speed = juce::jlimit(1.0f, 50.0f, newSpeed);
    }
    
    // Get current speed
    float getSpeed() const
    {
        return speed;
    }
};

//==============================================================================
// Envelope Editor Component
//==============================================================================
class EnvelopeEditor : public juce::Component
{
public:
    EnvelopeEditor(EnveFunc& ef) : enveFunc(ef)
    {
        setInterceptsMouseClicks(true, true);
        // Don't set opaque to false - we need paint() to be called!
    }
    
    void paint(juce::Graphics& g) override
    {
        // More opaque dark background for better visibility
       // g.fillAll(juce::Colour(0xff0a0a0a).withAlpha(0.95f));
        g.fillAll(juce::Colour(0xff0a0a0a).withAlpha(0.3f));
        // Brighter grid
        g.setColour(juce::Colour(0xff555555).withAlpha(0.8f));
        for (int i = 1; i < 4; ++i)
        {
            float x = getWidth() * i / 4.0f;
            g.drawVerticalLine((int)x, 0, (float)getHeight());
            float y = getHeight() * i / 4.0f;
            g.drawHorizontalLine((int)y, 0, (float)getWidth());
        }
        
        // Draw envelope curve with glow effect
        juce::Path curvePath;
        bool first = true;
        for (int x = 0; x < getWidth(); ++x)
        {
            float normX = (float)x / getWidth();
            float normY = enveFunc.func(normX);
            float y = getHeight() * (1.0f - normY);
            
            if (first)
            {
                curvePath.startNewSubPath((float)x, y);
                first = false;
            }
            else
            {
                curvePath.lineTo((float)x, y);
            }
        }
        
        // Draw thick glow
        g.setColour(juce::Colour(0xff00ffff).withAlpha(0.5f));
        g.strokePath(curvePath, juce::PathStrokeType(8.0f));
        
        // Draw main line - BRIGHT
        g.setColour(juce::Colour(0xff00ffff));
        g.strokePath(curvePath, juce::PathStrokeType(3.0f));
        
        // Draw control points - LARGER and BRIGHTER
        for (int i = 0; i < enveFunc.getNumPoints(); ++i)
        {
            auto pt = enveFunc.getPoint(i);
            float x = pt.x * getWidth();
            float y = (1.0f - pt.y) * getHeight();
            
            // Glow around point
            g.setColour(juce::Colour(0xffffff00).withAlpha(0.3f));
            g.fillEllipse(x - 8, y - 8, 16, 16);
            
            // Main point
            g.setColour(juce::Colours::yellow);
            g.fillEllipse(x - 6, y - 6, 12, 12);
            
            if (i == selectedPoint)
            {
                g.setColour(juce::Colour(0xff00ffff));
                g.drawEllipse(x - 9, y - 9, 18, 18, 3.0f);
            }
        }
    }
    
    void mouseDown(const juce::MouseEvent& e) override
    {
        selectedPoint = -1;
        
        for (int i = 0; i < enveFunc.getNumPoints(); ++i)
        {
            auto pt = enveFunc.getPoint(i);
            float x = pt.x * getWidth();
            float y = (1.0f - pt.y) * getHeight();
            
            if (std::abs(e.x - x) < 8 && std::abs(e.y - y) < 8)
            {
                selectedPoint = i;
                dragging = true;
                repaint();
                return;
            }
        }
        
        if (e.mods.isShiftDown())
        {
            float normX = (float)e.x / getWidth();
            float normY = 1.0f - ((float)e.y / getHeight());
            enveFunc.addPoint(normX, normY);
            repaint();
        }
    }
    
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (dragging && selectedPoint >= 0)
        {
            float normX = juce::jlimit(0.0f, 1.0f, (float)e.x / getWidth());
            float normY = juce::jlimit(0.0f, 1.0f, 1.0f - ((float)e.y / getHeight()));
            enveFunc.setPoint(selectedPoint, normX, normY);
            repaint();
        }
    }
    
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (e.mods.isRightButtonDown() && selectedPoint > 0 && selectedPoint < enveFunc.getNumPoints() - 1)
        {
            enveFunc.removePoint(selectedPoint);
            selectedPoint = -1;
            repaint();
        }
        dragging = false;
    }
    
private:
    EnveFunc& enveFunc;
    int selectedPoint = -1;
    bool dragging = false;
};

//==============================================================================
// Custom Rotary Slider
//==============================================================================
class CustomRotarySlider : public juce::Slider
{
public:
    CustomRotarySlider()
    {
        setSliderStyle(juce::Slider::RotaryVerticalDrag);
        setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        setRotaryParameters(juce::MathConstants<float>::pi * 1.2f,
                          juce::MathConstants<float>::pi * 2.8f, true);
    }
    
    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat().reduced(10);
        auto radius = juce::jmin(bounds.getWidth(), bounds.getHeight()) / 2.0f;
        auto centreX = bounds.getCentreX();
        auto centreY = bounds.getCentreY();
        auto angle = getRotaryParameters().startAngleRadians +
                     getValue() / (getMaximum() - getMinimum()) *
                     (getRotaryParameters().endAngleRadians - getRotaryParameters().startAngleRadians);
        
        // Draw outer ring
        g.setColour(juce::Colour(0xff333333));
        g.drawEllipse(centreX - radius, centreY - radius, radius * 2, radius * 2, 2.0f);
        
        // Draw arc
        juce::Path arcPath;
        arcPath.addCentredArc(centreX, centreY, radius, radius,
                            0.0f, getRotaryParameters().startAngleRadians, angle, true);
        
        g.setColour(juce::Colour(0xff00ff00));
        g.strokePath(arcPath, juce::PathStrokeType(3.0f));
        
        // Draw pointer
        juce::Path pointer;
        auto pointerLength = radius * 0.7f;
        auto pointerThickness = 3.0f;
        pointer.addRectangle(-pointerThickness * 0.5f, -radius, pointerThickness, pointerLength);
        g.setColour(juce::Colour(0xff00ffff));
        g.fillPath(pointer, juce::AffineTransform::rotation(angle).translated(centreX, centreY));
        
        // Draw center circle
        g.setColour(juce::Colour(0xff1a1a1a));
        g.fillEllipse(centreX - 8, centreY - 8, 16, 16);
    }
};

//==============================================================================
// Audio Processor
//==============================================================================
class SpecDriftAudioProcessor : public juce::AudioProcessor
{
public:
    SpecDriftAudioProcessor()
        : AudioProcessor(BusesProperties()
                        .withInput("Input", juce::AudioChannelSet::stereo(), true)
                        .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
          parameters(*this, nullptr, "Parameters", createParameterLayout()),
          stftL(&enveFunc),
          stftR(&enveFunc)
    {
    }
    
    ~SpecDriftAudioProcessor() override {}
    
    void prepareToPlay(double sampleRate, int samplesPerBlock) override {}
    void releaseResources() override {}
    
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override
    {
        return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }
    
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override
    {
        auto totalNumInputChannels = getTotalNumInputChannels();
        auto totalNumOutputChannels = getTotalNumOutputChannels();
        
        for (auto i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
            buffer.clear(i, 0, buffer.getNumSamples());
        
        const int numSamples = buffer.getNumSamples();
        float* wavbufl = buffer.getWritePointer(0);
        float* wavbufr = buffer.getWritePointer(1);
        
        // Get parameters first
        float lt = *parameters.getRawParameterValue("lt");
        float rt = *parameters.getRawParameterValue("rt");
        float fb = *parameters.getRawParameterValue("fb");
        float pw = *parameters.getRawParameterValue("pow");
        float bbr = *parameters.getRawParameterValue("bbr");
        float dry = *parameters.getRawParameterValue("dry");
        
        // MIDI DEBUG: Send note when processing starts (once per block)
        // Note 60 = Processing active
        // Note 61 = FFT processing happened
        // Note 62 = Audio output is non-zero
        static int debugCounter = 0;
        if (++debugCounter % 100 == 0) // Every 100 blocks
        {
            midiMessages.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)127), 0);
            midiMessages.addEvent(juce::MidiMessage::noteOff(1, 60), numSamples - 1);
        }
        
        // Process audio with delays
        lt = (std::exp(lt * 8.0f) - 1.0f) / (std::exp(8.0f) - 1.0f);
        rt = (std::exp(rt * 8.0f) - 1.0f) / (std::exp(8.0f) - 1.0f);
        
        float bbrsign = bbr > 0 ? 1.0f : -1.0f;
        bbr *= bbrsign;
        bbr = (std::exp(bbr * 8.0f) - 1.0f) / (std::exp(8.0f) - 1.0f);
        bbr *= bbrsign;
        
        float wetGain = 1.0f; // 100% wet for now to hear the effect clearly
        if (fb < 0) dry = -dry;
        
        swf.SetPow(pw);
        stftL.SetDelay(lt, rt, 0, fb, pw, bbr, dry);
        stftR.SetDelay(lt, rt, 0, fb, pw, bbr, dry);
        
        std::vector<float> tempL(numSamples);
        std::vector<float> tempR(numSamples);
        
        // Store input
        for (int i = 0; i < numSamples; ++i)
        {
            tempL[i] = wavbufl[i];
            tempR[i] = wavbufr[i];
        }
        
        // Process
        stftL.ProcessBlock(tempL.data(), wavbufl, numSamples);
        stftR.ProcessBlock(tempR.data(), wavbufr, numSamples);
        
        // MIDI DEBUG: Check if output has audio
        float maxOutput = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            maxOutput = std::max(maxOutput, std::abs(wavbufl[i]));
            maxOutput = std::max(maxOutput, std::abs(wavbufr[i]));
        }
        
        if (debugCounter % 100 == 0 && maxOutput > 0.001f) // Output has signal
        {
            // Map output level to MIDI velocity (0-127)
            int velocity = (int)juce::jlimit(0.0f, 127.0f, maxOutput * 127.0f);
            midiMessages.addEvent(juce::MidiMessage::noteOn(1, 62, (juce::uint8)velocity), 0);
            midiMessages.addEvent(juce::MidiMessage::noteOff(1, 62), numSamples - 1);
        }
        
        // Mix wet with original dry signal  
        for (int i = 0; i < numSamples; ++i)
        {
            wavbufl[i] = wavbufl[i] * wetGain + tempL[i] * (1.0f - wetGain);
            wavbufr[i] = wavbufr[i] * wetGain + tempR[i] * (1.0f - wetGain);
        }
        
        // Feed PROCESSED audio to waterfall display (AFTER processing!)
        swf.SetPow(pw);
        swf.ProcessBlockIn(wavbufl, numSamples);
    }
    
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    
    const juce::String getName() const override { return "SpecDrift"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return true; }  // Enable MIDI output for debugging
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "SpecDrift"; }
    void changeProgramName(int, const juce::String&) override {}
    
    void getStateInformation(juce::MemoryBlock& destData) override
    {
        juce::XmlElement xml("SpecDrift_Settings");
        
        auto envelopeXml = enveFunc.saveToXml();
        if (envelopeXml)
            xml.addChildElement(envelopeXml.release());
        
        auto state = parameters.copyState();
        xml.setAttribute("Knob_Data", state.toXmlString());
        
        juce::String xmlString = xml.toString();
        destData.append(xmlString.toRawUTF8(), xmlString.getNumBytesAsUTF8());
    }
    
    void setStateInformation(const void* data, int sizeInBytes) override
    {
        juce::String xmlString(static_cast<const char*>(data), sizeInBytes);
        std::unique_ptr<juce::XmlElement> xml(juce::XmlDocument::parse(xmlString));
        
        if (xml == nullptr || !xml->hasTagName("SpecDrift_Settings"))
            return;
        
        auto* envelopeXml = xml->getChildByName("EnvelopeData");
        if (envelopeXml)
            enveFunc.loadFromXml(envelopeXml);
        else
            enveFunc.resetToDefault();
        
        auto knobDataXml = xml->getStringAttribute("Knob_Data");
        if (knobDataXml.isNotEmpty())
            parameters.replaceState(juce::ValueTree::fromXml(knobDataXml));
    }
    
    juce::AudioProcessorValueTreeState parameters;
    EnveFunc enveFunc;
    SpecWaterFall swf;
    
private:
    SpecDrift2 stftL, stftR;
    
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout layout;
        layout.add(std::make_unique<juce::AudioParameterFloat>("lt", "Min Time", 0.0f, 1.0f, 0.0f));
        layout.add(std::make_unique<juce::AudioParameterFloat>("rt", "Max Time", 0.0f, 1.0f, 0.5f));
        layout.add(std::make_unique<juce::AudioParameterFloat>("fb", "Feedback", -1.0f, 1.0f, 0.0f));
        layout.add(std::make_unique<juce::AudioParameterFloat>("pow", "Power", -8.0f, 8.0f, 0.0f));
        layout.add(std::make_unique<juce::AudioParameterFloat>("bbr", "Barber Rate", -1.0f, 1.0f, 0.0f));
        layout.add(std::make_unique<juce::AudioParameterFloat>("dry", "Dry", 0.0f, 0.5f, 0.0f));
        return layout;
    }
    
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpecDriftAudioProcessor)
};

//==============================================================================
// Audio Processor Editor
//==============================================================================
class SpecDriftAudioProcessorEditor : public juce::AudioProcessorEditor
{
public:
    SpecDriftAudioProcessorEditor(SpecDriftAudioProcessor& p)
        : AudioProcessorEditor(&p), audioProcessor(p),
          envelopeEditor(p.enveFunc),
          waterfallUI(p.swf)
    {
        setSize(600, 500);
        
        // Setup sliders
        setupSlider(minSlider, "minf", "lt");
        setupSlider(maxSlider, "maxf", "rt");
        setupSlider(feedbackSlider, "feedback", "fb");
        setupSlider(powSlider, "pow", "pow");
        setupSlider(barberSlider, "barberate", "bbr");
        setupSlider(drySlider, "dry", "dry");
        
        // Setup labels
        setupLabel(minLabel, "minf");
        setupLabel(maxLabel, "maxf");
        setupLabel(feedbackLabel, "feedback");
        setupLabel(powLabel, "pow");
        setupLabel(barberLabel, "barberate");
        setupLabel(dryLabel, "dry");
        
        // Add waterfall first (back), then envelope on top (front)
        addAndMakeVisible(waterfallUI);
        addAndMakeVisible(envelopeEditor);
    }
    
    ~SpecDriftAudioProcessorEditor() override {}
    
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff0a0a0a));
        
        // Draw title and version
        g.setColour(juce::Colour(0xff00ff00));
        g.setFont(juce::FontOptions("Courier New", 20.0f, juce::Font::bold));
        g.drawText("L-MODEL SpecDrift", 10, 10, 200, 30, juce::Justification::left);
        
        // Version number in top right
        g.setFont(juce::FontOptions("Courier New", 14.0f, juce::Font::plain));
        g.setColour(juce::Colour(0xff666666));
        g.drawText("v1.0.8", getWidth() - 80, 10, 70, 30, juce::Justification::right);
        
        // Status indicators at bottom
        g.setFont(juce::FontOptions("Courier New", 10.0f, juce::Font::plain));
        g.setColour(juce::Colour(0xff888888));
        g.drawText("MIDI Debug: Note 60=ProcessActive | Note 62=OutputLevel", 10, getHeight() - 25, 400, 20, juce::Justification::left);
    }
    
    void resized() override
    {
        auto bounds = getLocalBounds();
        
        // Waterfall display at top (like in the screenshot)
        waterfallUI.setBounds(40, 50, bounds.getWidth() - 80, 150);
        
        // Envelope editor below waterfall (overlay area)
        envelopeEditor.setBounds(40, 50, bounds.getWidth() - 80, 150);
        
        // Sliders at bottom
        int sliderY = 220;
        int sliderWidth = 80;
        int sliderHeight = 100;
        int spacing = (bounds.getWidth() - 40 - sliderWidth * 6) / 5;
        
        int x = 20;
        minSlider.setBounds(x, sliderY, sliderWidth, sliderHeight);
        minLabel.setBounds(x, sliderY + sliderHeight, sliderWidth, 20);
        x += sliderWidth + spacing;
        
        maxSlider.setBounds(x, sliderY, sliderWidth, sliderHeight);
        maxLabel.setBounds(x, sliderY + sliderHeight, sliderWidth, 20);
        x += sliderWidth + spacing;
        
        feedbackSlider.setBounds(x, sliderY, sliderWidth, sliderHeight);
        feedbackLabel.setBounds(x, sliderY + sliderHeight, sliderWidth, 20);
        x += sliderWidth + spacing;
        
        powSlider.setBounds(x, sliderY, sliderWidth, sliderHeight);
        powLabel.setBounds(x, sliderY + sliderHeight, sliderWidth, 20);
        x += sliderWidth + spacing;
        
        barberSlider.setBounds(x, sliderY, sliderWidth, sliderHeight);
        barberLabel.setBounds(x, sliderY + sliderHeight, sliderWidth, 20);
        x += sliderWidth + spacing;
        
        drySlider.setBounds(x, sliderY, sliderWidth, sliderHeight);
        dryLabel.setBounds(x, sliderY + sliderHeight, sliderWidth, 20);
    }
    
private:
    SpecDriftAudioProcessor& audioProcessor;
    
    CustomRotarySlider minSlider, maxSlider, feedbackSlider, powSlider, barberSlider, drySlider;
    juce::Label minLabel, maxLabel, feedbackLabel, powLabel, barberLabel, dryLabel;
    
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> minAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> maxAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> feedbackAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> powAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> barberAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> dryAttachment;
    
    EnvelopeEditor envelopeEditor;
    SpecWaterFallUI waterfallUI;
    
    void setupSlider(CustomRotarySlider& slider, const juce::String& name, const juce::String& paramID)
    {
        addAndMakeVisible(slider);
        
        if (paramID == "lt")
            minAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                audioProcessor.parameters, paramID, slider);
        else if (paramID == "rt")
            maxAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                audioProcessor.parameters, paramID, slider);
        else if (paramID == "fb")
            feedbackAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                audioProcessor.parameters, paramID, slider);
        else if (paramID == "pow")
            powAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                audioProcessor.parameters, paramID, slider);
        else if (paramID == "bbr")
            barberAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                audioProcessor.parameters, paramID, slider);
        else if (paramID == "dry")
            dryAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                audioProcessor.parameters, paramID, slider);
    }
    
    void setupLabel(juce::Label& label, const juce::String& text)
    {
        addAndMakeVisible(label);
        label.setText(text, juce::dontSendNotification);
        label.setJustificationType(juce::Justification::centred);
        label.setColour(juce::Label::textColourId, juce::Colour(0xff00ff00));
        label.setFont(juce::FontOptions("Courier New", 12.0f, juce::Font::plain));
    }
    
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SpecDriftAudioProcessorEditor)
};

juce::AudioProcessorEditor* SpecDriftAudioProcessor::createEditor()
{
    return new SpecDriftAudioProcessorEditor(*this);
}
