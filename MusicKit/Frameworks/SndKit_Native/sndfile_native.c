/*
  sndfile_native.c
  Defined In: The MusicKit

  Description:
    Reads and writes sound files with macOS's AudioToolbox, behind the few
    libsndfile functions that the SndKit calls. See sndfile.h.
*/
#include <AudioToolbox/AudioToolbox.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/fcntl.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sndfile.h"

struct SNDFILE_tag {
    int fd, writing, channels;
    double rate;
    AudioFileID file;
    ExtAudioFileRef ext;
    char clientType;            /* 'f', 's' or 'i': what is being written */
    OSStatus error;
    char *comment;
};

static OSStatus openError;      /* of the last sf_open_fd() that failed */

/* The order is that of SFC_GET_FORMAT_MAJOR. */
static const struct { SF_FORMAT_INFO info; AudioFileTypeID type; } formats[] = {
    {{SF_FORMAT_AIFF, "AIFF (Apple/SGI)", "aiff"}, kAudioFileAIFFType},
    {{SF_FORMAT_AIFF, "AIFF (Apple/SGI)", "aif"}, kAudioFileAIFFType},
    {{SF_FORMAT_AU, "AU (Sun/NeXT)", "au"}, kAudioFileNextType},
    {{SF_FORMAT_AU, "AU (Sun/NeXT)", "snd"}, kAudioFileNextType},
    {{SF_FORMAT_WAV, "WAV (Microsoft)", "wav"}, kAudioFileWAVEType},
    {{SF_FORMAT_CAF, "CAF (Apple Core Audio File)", "caf"}, kAudioFileCAFType},
    {{SF_FORMAT_MPEG, "MPEG audio", "mp3"}, kAudioFileMP3Type},
    {{SF_FORMAT_MPEG, "MPEG audio", "m4a"}, kAudioFileM4AType},
};
#define FORMATS ((int) (sizeof(formats) / sizeof(formats[0])))

static OSStatus readAt(void *ref, SInt64 where, UInt32 want, void *data, UInt32 *got)
{
    ssize_t n = pread(((SNDFILE *) ref)->fd, data, want, where);

    *got = n < 0 ? 0 : (UInt32) n;
    return n < 0 ? kAudioFileUnspecifiedError : noErr;
}

static OSStatus writeAt(void *ref, SInt64 where, UInt32 want, const void *data, UInt32 *got)
{
    ssize_t n = pwrite(((SNDFILE *) ref)->fd, data, want, where);

    *got = n < 0 ? 0 : (UInt32) n;
    return n < 0 ? kAudioFileUnspecifiedError : noErr;
}

static SInt64 size(void *ref)
{
    struct stat st;

    return fstat(((SNDFILE *) ref)->fd, &st) == 0 ? st.st_size : 0;
}

static OSStatus setSize(void *ref, SInt64 length)
{
    return ftruncate(((SNDFILE *) ref)->fd, length) == 0 ? noErr : kAudioFileUnspecifiedError;
}

/* Native samples, interleaved, of the kind that the caller hands us. */
static OSStatus setClient(SNDFILE *sf, char type)
{
    AudioStreamBasicDescription d = {0};
    OSStatus err;

    if (sf->clientType == type)
        return noErr;
    d.mSampleRate = sf->rate;
    d.mFormatID = kAudioFormatLinearPCM;
    d.mFormatFlags = kAudioFormatFlagIsPacked | kAudioFormatFlagsNativeEndian
                     | (type == 'f' ? kAudioFormatFlagIsFloat : kAudioFormatFlagIsSignedInteger);
    d.mBitsPerChannel = type == 's' ? 16 : 32;
    d.mChannelsPerFrame = sf->channels;
    d.mFramesPerPacket = 1;
    d.mBytesPerFrame = d.mBytesPerPacket = d.mBitsPerChannel / 8 * sf->channels;
    err = ExtAudioFileSetProperty(sf->ext, kExtAudioFileProperty_ClientDataFormat, sizeof(d), &d);
    if (err == noErr)
        sf->clientType = type;
    return err;
}

/* The comment in a NeXT header, or the one among the file's properties. */
static void findComment(SNDFILE *sf)
{
    unsigned char h[8];
    UInt32 n = sizeof(CFDictionaryRef);
    CFDictionaryRef d = NULL;

    if (pread(sf->fd, h, 8, 0) == 8 && !memcmp(h, ".snd", 4)) {
        uint32_t start = (uint32_t) h[4] << 24 | h[5] << 16 | h[6] << 8 | h[7];

        if (start > 24 && start < 1 << 20 && (sf->comment = calloc(1, start - 23)))
            pread(sf->fd, sf->comment, start - 24, 24);
    }
    else if (AudioFileGetProperty(sf->file, kAudioFilePropertyInfoDictionary, &n, &d) == noErr && d) {
        CFStringRef s = CFDictionaryGetValue(d, CFSTR(kAFInfoDictionary_Comments));

        if (s && CFGetTypeID(s) == CFStringGetTypeID()) {
            CFIndex room = CFStringGetMaximumSizeForEncoding(CFStringGetLength(s),
                                                             kCFStringEncodingUTF8) + 1;
            if ((sf->comment = calloc(1, room)))
                CFStringGetCString(s, sf->comment, room, kCFStringEncodingUTF8);
        }
        CFRelease(d);
    }
    /* Callers make an NSString of it, which must not fail. */
    if (sf->comment) {
        CFStringRef s = CFStringCreateWithCString(NULL, sf->comment, kCFStringEncodingUTF8);

        if (s && sf->comment[0])
            CFRelease(s);
        else {
            if (s)
                CFRelease(s);
            free(sf->comment);
            sf->comment = NULL;
        }
    }
}

static OSStatus openToRead(SNDFILE *sf, SF_INFO *info)
{
    AudioStreamBasicDescription d;
    UInt32 n = sizeof(d);
    SInt64 frames = 0;
    AudioFileTypeID type = 0, hint = 0;
    char path[MAXPATHLEN], *dot;
    OSStatus err;
    int i;

    if (fcntl(sf->fd, F_GETPATH, path) == 0 && (dot = strrchr(path, '.')))
        for (i = 0; i < FORMATS; i++)
            if (!strcasecmp(dot + 1, formats[i].info.extension))
                hint = formats[i].type;
    err = AudioFileOpenWithCallbacks(sf, readAt, NULL, size, NULL, hint, &sf->file);
    if (err != noErr && hint)           /* misnamed, perhaps */
        err = AudioFileOpenWithCallbacks(sf, readAt, NULL, size, NULL, 0, &sf->file);
    if (err != noErr
        || (err = ExtAudioFileWrapAudioFileID(sf->file, false, &sf->ext)) != noErr
        || (err = ExtAudioFileGetProperty(sf->ext, kExtAudioFileProperty_FileDataFormat, &n, &d)) != noErr)
        return err;
    sf->channels = d.mChannelsPerFrame;
    sf->rate = d.mSampleRate;
    if ((err = setClient(sf, 'f')) != noErr)
        return err;
    n = sizeof(frames);
    if ((err = ExtAudioFileGetProperty(sf->ext, kExtAudioFileProperty_FileLengthFrames, &n, &frames)) != noErr)
        return err;
    findComment(sf);

    memset(info, 0, sizeof(*info));
    info->frames = frames;
    info->samplerate = (int) (sf->rate + 0.5);
    info->channels = sf->channels;
    info->sections = info->seekable = 1;
    n = sizeof(type);
    AudioFileGetProperty(sf->file, kAudioFilePropertyFileFormat, &n, &type);
    if (type == kAudioFileAIFCType)
        type = kAudioFileAIFFType;
    info->format = SF_FORMAT_MPEG;
    for (i = 0; i < FORMATS; i++)
        if (formats[i].type == type)
            info->format = formats[i].info.format;
    if (d.mFormatID == kAudioFormatULaw)
        info->format |= SF_FORMAT_ULAW;
    else if (d.mFormatID == kAudioFormatLinearPCM && d.mFormatFlags & kAudioFormatFlagIsFloat)
        info->format |= d.mBitsPerChannel == 64 ? SF_FORMAT_DOUBLE : SF_FORMAT_FLOAT;
    else if (d.mFormatID == kAudioFormatLinearPCM)
        info->format |= d.mBitsPerChannel / 8;
    return noErr;
}

static OSStatus openToWrite(SNDFILE *sf, const SF_INFO *info)
{
    AudioStreamBasicDescription d = {0};
    AudioFileTypeID type = kAudioFileAIFFType;
    int major = info->format & SF_FORMAT_TYPEMASK, sub = info->format & SF_FORMAT_SUBMASK;
    int isFloat = sub == SF_FORMAT_FLOAT || sub == SF_FORMAT_DOUBLE, i;
    OSStatus err;

    for (i = 0; i < FORMATS; i++)
        if (formats[i].info.format == major)
            type = formats[i].type;
    if (major == SF_FORMAT_AIFF && (isFloat || sub == SF_FORMAT_ULAW))
        type = kAudioFileAIFCType;      /* AIFF proper has only integers */
    sf->channels = d.mChannelsPerFrame = info->channels;
    sf->rate = d.mSampleRate = info->samplerate;
    d.mFramesPerPacket = 1;
    if (sub == SF_FORMAT_ULAW) {
        d.mFormatID = kAudioFormatULaw;
        d.mBitsPerChannel = 8;
    }
    else {
        d.mFormatID = kAudioFormatLinearPCM;
        d.mBitsPerChannel = sub == SF_FORMAT_DOUBLE ? 64 : sub == SF_FORMAT_FLOAT ? 32 : 8 * sub;
        d.mFormatFlags = kAudioFormatFlagIsPacked;
        if (isFloat)
            d.mFormatFlags |= kAudioFormatFlagIsFloat;
        else if (!(major == SF_FORMAT_WAV && sub == SF_FORMAT_PCM_S8))
            d.mFormatFlags |= kAudioFormatFlagIsSignedInteger;  /* WAV's bytes are unsigned */
        if (major == SF_FORMAT_AIFF || major == SF_FORMAT_AU)
            d.mFormatFlags |= kAudioFormatFlagIsBigEndian;
    }
    d.mBytesPerFrame = d.mBytesPerPacket = d.mBitsPerChannel / 8 * info->channels;
    err = AudioFileInitializeWithCallbacks(sf, readAt, writeAt, size, setSize, type, &d, 0, &sf->file);
    if (err == noErr)
        err = ExtAudioFileWrapAudioFileID(sf->file, true, &sf->ext);
    return err;
}

/* The descriptor is duplicated, because callers go on to close it too. */
SNDFILE *sf_open_fd(int fd, int mode, SF_INFO *info, int closeDescriptor)
{
    SNDFILE *sf = calloc(1, sizeof(SNDFILE));

    if (!sf)
        return NULL;
    sf->fd = dup(fd);
    sf->writing = mode == SFM_WRITE;
    if (sf->fd < 0)
        openError = kAudioFileFileNotFoundError;
    else
        openError = sf->writing ? openToWrite(sf, info) : openToRead(sf, info);
    if (openError != noErr) {
        OSStatus err = openError;

        sf_close(sf);
        openError = err;
        return NULL;
    }
    return sf;
}

int sf_close(SNDFILE *sf)
{
    OSStatus err = noErr, err2 = noErr;

    if (!sf)
        return 0;
    if (sf->ext)
        err = ExtAudioFileDispose(sf->ext);
    if (sf->file)
        err2 = AudioFileClose(sf->file);
    if (sf->fd >= 0)
        close(sf->fd);
    free(sf->comment);
    free(sf);
    return err != noErr ? err : err2;
}

int sf_error(SNDFILE *sf)
{
    return sf ? sf->error : openError;
}

const char *sf_error_number(int error)
{
    static char text[64];
    unsigned e = CFSwapInt32HostToBig(error);

    switch (error) {
    case noErr: return "No error";
    case kAudioFileFileNotFoundError: return "No such file";
    case kAudioFileUnsupportedFileTypeError:
    case kAudioFileInvalidFileError: return "Not a sound file that macOS can read";
    case kAudioFileUnsupportedDataFormatError: return "This kind of file cannot hold such samples";
    }
    if (error > 0x20000000)
        snprintf(text, sizeof(text), "AudioToolbox error '%.4s'", (char *) &e);
    else
        snprintf(text, sizeof(text), "AudioToolbox error %d", error);
    return text;
}

const char *sf_strerror(SNDFILE *sf)
{
    return sf_error_number(sf_error(sf));
}

/* As in libsndfile, 0 means success, except for what asks for a yes or no. */
int sf_command(SNDFILE *sf, int command, void *data, int size)
{
    SF_FORMAT_INFO *f = data;
    int i;

    switch (command) {
    case SFC_GET_FORMAT_MAJOR_COUNT:
        *(int *) data = FORMATS;
        return 0;
    case SFC_GET_FORMAT_MAJOR:
        if (f->format < 0 || f->format >= FORMATS)
            return 1;
        *f = formats[f->format].info;
        return 0;
    case SFC_GET_FORMAT_INFO:
        for (i = 0; i < FORMATS; i++)
            if (formats[i].info.format == (f->format & SF_FORMAT_TYPEMASK)) {
                *f = formats[i].info;
                return 0;
            }
        return 1;
    case SFC_GET_LOG_INFO:
        return snprintf(data, size, "%s", sf_strerror(sf));
    }
    return 0;                                   /* SFC_GET_LOOP_INFO: none known */
}

int sf_format_check(const SF_INFO *info)
{
    int major = info->format & SF_FORMAT_TYPEMASK, sub = info->format & SF_FORMAT_SUBMASK;

    return (major == SF_FORMAT_WAV || major == SF_FORMAT_AIFF || major == SF_FORMAT_AU
            || major == SF_FORMAT_CAF)
           && sub && info->channels > 0 && info->samplerate > 0;
}

const char *sf_get_string(SNDFILE *sf, int which)
{
    return which == SF_STR_COMMENT ? sf->comment : NULL;
}

/* Not every kind of file has room for a comment; then it is left out. */
int sf_set_string(SNDFILE *sf, int which, const char *string)
{
    CFStringRef s = string ? CFStringCreateWithCString(NULL, string, kCFStringEncodingUTF8) : NULL;

    if (s) {
        CFStringRef key = CFSTR(kAFInfoDictionary_Comments);
        CFDictionaryRef d = CFDictionaryCreate(NULL, (const void **) &key, (const void **) &s, 1,
                                               &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
        if (string[0])
            AudioFileSetProperty(sf->file, kAudioFilePropertyInfoDictionary, sizeof(d), &d);
        CFRelease(d);
        CFRelease(s);
    }
    return 0;
}

sf_count_t sf_seek(SNDFILE *sf, sf_count_t frames, int whence)
{
    sf->error = whence == SEEK_SET ? ExtAudioFileSeek(sf->ext, frames) : kAudio_ParamError;
    return sf->error == noErr ? frames : -1;
}

/* Samples are counted one by one, not as frames, in all of these. */
static sf_count_t transfer(SNDFILE *sf, char type, void *data, sf_count_t samples)
{
    int width = type == 's' ? 2 : 4;
    sf_count_t frames = samples / sf->channels, done = 0;

    if ((sf->error = setClient(sf, type)) != noErr)
        return sf->writing ? 0 : -1;
    while (done < frames) {
        UInt32 n = frames - done > 65536 ? 65536 : (UInt32) (frames - done);
        AudioBufferList b = {1, {{sf->channels, n * sf->channels * width,
                                  (char *) data + done * sf->channels * width}}};

        sf->error = sf->writing ? ExtAudioFileWrite(sf->ext, n, &b) : ExtAudioFileRead(sf->ext, &n, &b);
        if (sf->error != noErr || n == 0)
            break;
        done += n;
    }
    return done || sf->error == noErr || sf->writing ? done * sf->channels : -1;
}

sf_count_t sf_read_float(SNDFILE *sf, float *data, sf_count_t samples)
{
    return transfer(sf, 'f', data, samples);
}

sf_count_t sf_write_float(SNDFILE *sf, const float *data, sf_count_t samples)
{
    return transfer(sf, 'f', (void *) data, samples);
}

sf_count_t sf_write_short(SNDFILE *sf, const short *data, sf_count_t samples)
{
    return transfer(sf, 's', (void *) data, samples);
}

sf_count_t sf_write_int(SNDFILE *sf, const int *data, sf_count_t samples)
{
    return transfer(sf, 'i', (void *) data, samples);
}
