/* looptest: WASAPI loopback check for winecoreaudio's loopback bus.
 *
 *   looptest play <hz> <seconds> [amplitude] [rate channels bits]   shared-mode tone on the default output
 *   looptest rec <seconds> <out.wav> [event|polled] [name]         loopback capture of the default output,
 *                                                                  mix format, polled (or event driven);
 *                                                                  with a name: of the first render endpoint
 *                                                                  whose name contains it, present or not
 *                                                                  (a device that left, like headphones)
 * rec prints per-second RMS/peak and the tone frequency it sees (zero crossings of the left channel),
 * then how the packets were stamped: QPC position against the counter at the read (lag) and against
 * the previous packet (step error), and whether the device position counts the frames. */
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WAVE_FORMAT_EXTENSIBLE
#define WAVE_FORMAT_EXTENSIBLE 0xFFFE
#endif
DEFINE_GUID(SUBTYPE_PCM, 0x00000001, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);
DEFINE_GUID(SUBTYPE_FLOAT, 0x00000003, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);

#define CHECK(hr, what) do { if (FAILED(hr)) { printf("%s failed: 0x%08lx\n", what, (unsigned long)(hr)); return 1; } } while (0)

static IMMDevice *default_output(void)
{
    IMMDeviceEnumerator *e = NULL;
    IMMDevice *dev = NULL;
    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&e))) return NULL;
    IMMDeviceEnumerator_GetDefaultAudioEndpoint(e, eRender, eConsole, &dev);
    IMMDeviceEnumerator_Release(e);
    return dev;
}

#include <functiondiscoverykeys_devpkey.h>

/* the first render endpoint, in any state, whose friendly name contains the text */
static IMMDevice *named_output(const char *text)
{
    IMMDeviceEnumerator *e = NULL;
    IMMDeviceCollection *all = NULL;
    IMMDevice *dev = NULL, *found = NULL;
    UINT count = 0, i;

    if (FAILED(CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL, &IID_IMMDeviceEnumerator, (void **)&e))) return NULL;
    if (SUCCEEDED(IMMDeviceEnumerator_EnumAudioEndpoints(e, eRender, DEVICE_STATEMASK_ALL, &all))) IMMDeviceCollection_GetCount(all, &count);
    for (i = 0; i < count && !found; i++)
    {
        IPropertyStore *props = NULL;
        PROPVARIANT name;
        DWORD state = 0;
        char buf[256] = "";

        if (FAILED(IMMDeviceCollection_Item(all, i, &dev))) continue;
        PropVariantInit(&name);
        if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &props)))
        {
            if (SUCCEEDED(IPropertyStore_GetValue(props, &PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR)
                WideCharToMultiByte(CP_UTF8, 0, name.pwszVal, -1, buf, sizeof(buf), NULL, NULL);
            IPropertyStore_Release(props);
        }
        IMMDevice_GetState(dev, &state);
        printf("endpoint %u: \"%s\" state %lu%s\n", i, buf, state, strstr(buf, text) ? "  <- this one" : "");
        if (strstr(buf, text)) found = dev; else IMMDevice_Release(dev);
        PropVariantClear(&name);
    }
    if (all) IMMDeviceCollection_Release(all);
    IMMDeviceEnumerator_Release(e);
    return found;
}

static int is_float(const WAVEFORMATEX *f)
{
    if (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) return 1;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE) return IsEqualGUID(&((const WAVEFORMATEXTENSIBLE *)f)->SubFormat, &SUBTYPE_FLOAT);
    return 0;
}

static int play(int argc, char **argv)
{
    double hz = atof(argv[2]), seconds = atof(argv[3]), amp = argc > 4 ? atof(argv[4]) : 0.002, phase = 0;
    IMMDevice *dev = default_output();
    IAudioClient *client = NULL;
    IAudioRenderClient *render = NULL;
    WAVEFORMATEX *mix = NULL, custom, *fmt;
    UINT32 bufsize, padding, n, i, c;
    UINT64 total = 0, want;
    BYTE *data;
    HRESULT hr;

    if (!dev) { printf("no default output\n"); return 1; }
    hr = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client); CHECK(hr, "Activate");
    hr = IAudioClient_GetMixFormat(client, &mix); CHECK(hr, "GetMixFormat");
    fmt = mix;
    if (argc > 7)
    {
        memset(&custom, 0, sizeof(custom));
        custom.nSamplesPerSec = atoi(argv[5]); custom.nChannels = atoi(argv[6]); custom.wBitsPerSample = atoi(argv[7]);
        custom.wFormatTag = custom.wBitsPerSample == 32 && argc > 8 ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
        custom.nBlockAlign = custom.nChannels * custom.wBitsPerSample / 8;
        custom.nAvgBytesPerSec = custom.nSamplesPerSec * custom.nBlockAlign;
        fmt = &custom;
    }
    printf("play: %g Hz %g s amp %g, %lu Hz %u ch %u bit %s\n", hz, seconds, amp, fmt->nSamplesPerSec, fmt->nChannels,
           fmt->wBitsPerSample, is_float(fmt) ? "float" : "pcm");
    hr = IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, fmt, NULL); CHECK(hr, "Initialize");
    hr = IAudioClient_GetBufferSize(client, &bufsize); CHECK(hr, "GetBufferSize");
    hr = IAudioClient_GetService(client, &IID_IAudioRenderClient, (void **)&render); CHECK(hr, "GetService");
    hr = IAudioClient_Start(client); CHECK(hr, "Start");
    want = (UINT64)(seconds * fmt->nSamplesPerSec);
    while (total < want)
    {
        IAudioClient_GetCurrentPadding(client, &padding);
        n = bufsize - padding;
        if (n > want - total) n = (UINT32)(want - total);
        if (!n) { Sleep(5); continue; }
        hr = IAudioRenderClient_GetBuffer(render, n, &data); CHECK(hr, "GetBuffer");
        for (i = 0; i < n; i++)
        {
            double v = amp * sin(phase);
            phase += 2 * M_PI * hz / fmt->nSamplesPerSec;
            for (c = 0; c < fmt->nChannels; c++)
            {
                BYTE *p = data + (i * fmt->nChannels + c) * (fmt->wBitsPerSample / 8);
                double s = c < 2 ? v : 0;
                if (is_float(fmt)) *(float *)p = (float)s;
                else if (fmt->wBitsPerSample == 16) *(short *)p = (short)(s * 32767);
                else if (fmt->wBitsPerSample == 32) *(int *)p = (int)(s * 2147483647.0);
                else if (fmt->wBitsPerSample == 24) { int q = (int)(s * 8388607); p[0] = q; p[1] = q >> 8; p[2] = q >> 16; }
                else *p = (BYTE)(s * 127 + 128);
            }
        }
        IAudioRenderClient_ReleaseBuffer(render, n, 0);
        total += n;
        Sleep(5);
    }
    Sleep(300);
    IAudioClient_Stop(client);
    printf("play: done, %llu frames\n", (unsigned long long)total);
    return 0;
}

static int rec(int argc, char **argv)
{
    double seconds = atof(argv[2]);
    const char *path = argv[3];
    BOOL use_event = argc > 4 && !strcmp(argv[4], "event");
    IMMDevice *dev = argc > 5 ? named_output(argv[5]) : default_output();
    IAudioClient *client = NULL;
    IAudioCaptureClient *capture = NULL;
    WAVEFORMATEX *mix = NULL;
    HANDLE event = NULL;
    FILE *out;
    UINT32 packet, frames, i, rate, ch, sec_frames = 0, crossings = 0, second = 0;
    UINT64 total = 0, want, devpos, qpcpos, last_dev = 0, last_qpc = 0;
    double sumsq = 0, peak = 0, prev = 0, lag, lag_min = 1e30, lag_max = -1e30, lag_sum = 0, step, step_max = 0;
    UINT32 packets = 0, last_frames = 0, negative = 0, dev_jumps = 0;
    LARGE_INTEGER now, qfreq;
    DWORD flags, start;
    BYTE *data;
    HRESULT hr;
    struct { char riff[4]; DWORD size; char wave[4]; char fmt[4]; DWORD fmtsize; WORD tag, channels; DWORD rate, bytes; WORD align, bits;
             char dat[4]; DWORD datasize; } hdr;

    if (!dev) { printf("no such output\n"); return 1; }
    hr = IMMDevice_Activate(dev, &IID_IAudioClient, CLSCTX_ALL, NULL, (void **)&client); CHECK(hr, "Activate");
    hr = IAudioClient_GetMixFormat(client, &mix); CHECK(hr, "GetMixFormat");
    rate = mix->nSamplesPerSec; ch = mix->nChannels;
    printf("rec: mix format %lu Hz %u ch %u bit %s, %s\n", mix->nSamplesPerSec, mix->nChannels, mix->wBitsPerSample,
           is_float(mix) ? "float" : "pcm", use_event ? "event driven" : "polled");
    if (!is_float(mix) || mix->wBitsPerSample != 32) { printf("rec: expected a float32 mix format\n"); return 1; }
    hr = IAudioClient_Initialize(client, AUDCLNT_SHAREMODE_SHARED,
                                 AUDCLNT_STREAMFLAGS_LOOPBACK | (use_event ? AUDCLNT_STREAMFLAGS_EVENTCALLBACK : 0),
                                 10000000, 0, mix, NULL);
    CHECK(hr, "Initialize(LOOPBACK)");
    if (use_event)
    {
        event = CreateEventW(NULL, FALSE, FALSE, NULL);
        hr = IAudioClient_SetEventHandle(client, event); CHECK(hr, "SetEventHandle");
    }
    hr = IAudioClient_GetService(client, &IID_IAudioCaptureClient, (void **)&capture); CHECK(hr, "GetService(capture)");
    hr = IAudioClient_Start(client); CHECK(hr, "Start");

    if (!(out = fopen(path, "wb"))) { printf("cannot write %s\n", path); return 1; }
    memset(&hdr, 0, sizeof(hdr));
    fwrite(&hdr, sizeof(hdr), 1, out);
    want = (UINT64)(seconds * rate);
    start = GetTickCount();
    while (total < want && GetTickCount() - start < (DWORD)(seconds * 1000) + 3000)
    {
        if (use_event) WaitForSingleObject(event, 200); else Sleep(10);
        for (;;)
        {
            hr = IAudioCaptureClient_GetNextPacketSize(capture, &packet);
            if (FAILED(hr) || !packet) break;
            hr = IAudioCaptureClient_GetBuffer(capture, &data, &frames, &flags, &devpos, &qpcpos);
            if (hr != S_OK) break;
            QueryPerformanceCounter(&now);
            QueryPerformanceFrequency(&qfreq);
            if ((INT64)qpcpos < 0) negative++;
            lag = ((double)now.QuadPart / qfreq.QuadPart - (double)(INT64)qpcpos / 1e7) * 1000.0;
            if (lag < lag_min) lag_min = lag;
            if (lag > lag_max) lag_max = lag;
            lag_sum += lag;
            if (packets)
            {
                step = fabs(((double)(INT64)(qpcpos - last_qpc) / 1e7 - (double)last_frames / rate) * 1000.0);
                if (step > step_max) step_max = step;
                if (devpos != last_dev + last_frames) dev_jumps++;
            }
            last_qpc = qpcpos; last_dev = devpos; last_frames = frames; packets++;
            fwrite(data, mix->nBlockAlign, frames, out);
            for (i = 0; i < frames; i++)
            {
                double l = ((float *)data)[i * ch];
                sumsq += l * l;
                if (fabs(l) > peak) peak = fabs(l);
                if (prev < 0 && l >= 0) crossings++;
                prev = l;
                if (++sec_frames == rate)
                {
                    printf("rec: second %u rms %.6f peak %.6f tone %u Hz\n", second++, sqrt(sumsq / rate), peak, crossings);
                    sumsq = peak = 0; crossings = 0; sec_frames = 0;
                }
            }
            total += frames;
            IAudioCaptureClient_ReleaseBuffer(capture, frames);
        }
    }
    IAudioClient_Stop(client);
    memcpy(hdr.riff, "RIFF", 4); memcpy(hdr.wave, "WAVE", 4); memcpy(hdr.fmt, "fmt ", 4); memcpy(hdr.dat, "data", 4);
    hdr.fmtsize = 16; hdr.tag = 3; hdr.channels = ch; hdr.rate = rate; hdr.align = mix->nBlockAlign; hdr.bits = 32;
    hdr.bytes = rate * mix->nBlockAlign; hdr.datasize = (DWORD)(total * mix->nBlockAlign); hdr.size = hdr.datasize + sizeof(hdr) - 8;
    fseek(out, 0, SEEK_SET);
    fwrite(&hdr, sizeof(hdr), 1, out);
    fclose(out);
    printf("rec: done, %llu frames in %lu ms (%.1f%% of real time)\n", (unsigned long long)total, GetTickCount() - start,
           100.0 * total / rate / ((GetTickCount() - start) / 1000.0));
    if (packets)
        printf("rec: %u packets, qpc lag ms min %.2f avg %.2f max %.2f, step error max %.3f ms, negative qpc %u, devpos jumps %u\n",
               packets, lag_min, lag_sum / packets, lag_max, step_max, negative, dev_jumps);
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (argc >= 4 && !strcmp(argv[1], "play")) return play(argc, argv);
    if (argc >= 4 && !strcmp(argv[1], "rec")) return rec(argc, argv);
    printf("usage: looptest play <hz> <seconds> [amplitude] [rate channels bits [float]]\n       looptest rec <seconds> <out.wav> [event]\n");
    return 1;
}
