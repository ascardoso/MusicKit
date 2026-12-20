/*
  sndfile.h
  Defined In: The MusicKit

  Description:
    The part of libsndfile's interface that the SndKit uses, for building
    without that library: sndfile_native.c provides it with macOS's own
    AudioToolbox. Only native.mk puts this folder on the include path, so a
    build that has the real libsndfile is not affected.
*/
#ifndef __MK_sndfile_native_H___
#define __MK_sndfile_native_H___

#include <stdint.h>

typedef struct SNDFILE_tag SNDFILE;
typedef int64_t sf_count_t;

typedef struct {
    sf_count_t frames;
    int samplerate, channels, format, sections, seekable;
} SF_INFO;

typedef struct {
    int format;
    const char *name, *extension;
} SF_FORMAT_INFO;

typedef struct {
    short time_sig_num, time_sig_den;
    int loop_mode, num_beats;
    float bpm;
    int root_key, future[6];
} SF_LOOP_INFO;

enum {
    SF_FORMAT_WAV = 0x010000, SF_FORMAT_AIFF = 0x020000, SF_FORMAT_AU = 0x030000,
    SF_FORMAT_CAF = 0x180000, SF_FORMAT_MPEG = 0x230000,    /* the last only for reading */
    SF_FORMAT_PCM_S8 = 1, SF_FORMAT_PCM_16, SF_FORMAT_PCM_24, SF_FORMAT_PCM_32,
    SF_FORMAT_PCM_U8, SF_FORMAT_FLOAT, SF_FORMAT_DOUBLE, SF_FORMAT_ULAW = 0x10,
    SF_FORMAT_SUBMASK = 0xFFFF, SF_FORMAT_TYPEMASK = 0x0FFF0000
};
enum { SFM_READ = 0x10, SFM_WRITE = 0x20 };
enum { SF_ERR_NO_ERROR = 0 };
enum { SF_STR_COMMENT = 5 };
enum { SF_LOOP_NONE = 800, SF_LOOP_FORWARD, SF_LOOP_BACKWARD };
enum {
    SFC_GET_LOG_INFO = 0x1001, SFC_GET_FORMAT_INFO = 0x1028,
    SFC_GET_FORMAT_MAJOR_COUNT = 0x1030, SFC_GET_FORMAT_MAJOR = 0x1031,
    SFC_GET_LOOP_INFO = 0x10E0
};

SNDFILE *sf_open_fd(int fd, int mode, SF_INFO *info, int closeDescriptor);
int sf_close(SNDFILE *sf);
int sf_error(SNDFILE *sf);
const char *sf_strerror(SNDFILE *sf);
const char *sf_error_number(int error);
int sf_command(SNDFILE *sf, int command, void *data, int size);
int sf_format_check(const SF_INFO *info);
const char *sf_get_string(SNDFILE *sf, int which);
int sf_set_string(SNDFILE *sf, int which, const char *string);
sf_count_t sf_seek(SNDFILE *sf, sf_count_t frames, int whence);
sf_count_t sf_read_float(SNDFILE *sf, float *data, sf_count_t samples);
sf_count_t sf_write_float(SNDFILE *sf, const float *data, sf_count_t samples);
sf_count_t sf_write_short(SNDFILE *sf, const short *data, sf_count_t samples);
sf_count_t sf_write_int(SNDFILE *sf, const int *data, sf_count_t samples);

#endif
