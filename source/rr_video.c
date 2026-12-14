/* rr_video.c -- the game's intro movie: res/raw/test.mp4 in the APK (H.264
 * 1280x720 + AAC: the Namco Bandai and Ridge Racer logos).
 *
 * On Android the library calls RidgeRacerActivity.PlayIntroVideo, a VideoView
 * plays the file over the splash, and the Java calls the native
 * ContinueSplashUpdate when it is over. Here rr_java.c passes the request on
 * (rr_video_request) and port_gl_before_swap, on the engine's thread before
 * each swap, starts it and draws it over the splash until it ends or a
 * button or a touch skips it; then the splash goes on (rr_java_continue).
 *
 * FFmpeg (ffmpeg32: the MP4 demuxer, the H.264 and AAC decoders) decodes it on
 * a thread of its own; each picture is converted to RGBA (NEON) and drawn as
 * a textured quad. All the sound is decoded before the first picture and
 * played by a thread of this file straight into audout, while the game's
 * OpenSL output is paused (dcr_audio_pause): each buffer of it is taken from
 * where the pictures' clock says it will be heard.
 *
 * Adapted from aks796's pvz_touch_nx (pvz_video.c, MIT). This file is
 * compiled with -fno-short-enums, as FFmpeg is. MIT.
 */
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <arm_neon.h>
#include <malloc.h>
#include <stddef.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "rr.h"
#include "config.h"
#include "dcr_path.h"
#include "dcr_time.h"
#include "gl_blit.h"
#include "gl_layer.h"
#include "util.h"

#if !DCR_VIDEO /* built without FFmpeg: the game's movie is skipped */
static char g_pending[256];
void rr_video_request(const char *name) { snprintf(g_pending, sizeof g_pending, "%s", name); }
int rr_video_pending(void) { return 0; }
int rr_video_begin(void) { return 0; }
int rr_video_active(void) { return 0; }
void rr_video_skip(void) {}
void rr_video_draw(void) {}
void rr_video_end(void) {}
void port_gl_before_swap(void) {
  if (g_pending[0]) { /* no FFmpeg: no movie, the splash goes on */
    g_pending[0] = 0;
    rr_java_continue();
  }
}
#else

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>

#include "rt_audout.h"
void dcr_audio_pause(int paused); /* opensles.c */

/* ffmpeg32's H.264 without HEVC calls this (its README); nothing fills the
 * film grain parameters without HEVC, so there is nothing to free
 * (as stevenrpg_nx's su_video.c) */
void ff_aom_uninit_film_grain_params(void *p);
void ff_aom_uninit_film_grain_params(void *p) { (void)p; }

void dcr_window_size(int *w, int *h);
void dcr_boost_hold(int on); /* dcr_boost.c */

#define NSLOT 4 /* pictures decoded ahead */
/* the track (libfaac, muxed with no edit list) keeps the encoder's priming on
 * its timeline: the sound proper starts this many frames after the pictures' 0 */
#define AAC_PRIMING 1024

static char g_pending[256];

static struct {
  Mutex lock;
  int open, playing, finished;
  volatile int stop, skip, eof;
  uint8_t *file;
  size_t file_len;
  int64_t file_pos;
  AVFormatContext *fmt;
  AVIOContext *io;
  AVCodecContext *vdec, *adec;
  int vs, as;
  double vtb; /* the video stream's time base, in seconds */
  Thread thread;
  int thread_on;
  int w, h;
  uint8_t *rgba[NSLOT];
  double pts[NSLOT];
  volatile int ready[NSLOT];
  int shown; /* the slot on the texture; -1 none */
  double shown_pts;
  int started; /* the clock runs */
  u64 t0;
  /* sound: all of it, s16 stereo at arate */
  int16_t *pcm;
  size_t pcm_cap, pcm_frames; /* frames decoded */
  int arate;
  double atb;   /* the sound stream's time base, in seconds */
  double apts0; /* the time of the first sound frame */
  double apos;  /* next frame to play */
  int amixed;   /* apos was set from the clock */
  int resyncs;
  volatile int audio_go;
} V = {.vs = -1, .as = -1, .shown = -1};

/* ------------------------------------------------------------ the file */
static int io_read(void *opaque, uint8_t *buf, int n) {
  (void)opaque;
  const int64_t left = (int64_t)V.file_len - V.file_pos;
  if (left <= 0)
    return AVERROR_EOF;
  if (n > left)
    n = (int)left;
  memcpy(buf, V.file + V.file_pos, (size_t)n);
  V.file_pos += n;
  return n;
}

static int64_t io_seek(void *opaque, int64_t off, int whence) {
  (void)opaque;
  if (whence == AVSEEK_SIZE)
    return (int64_t)V.file_len;
  whence &= ~AVSEEK_FORCE;
  int64_t p = whence == SEEK_SET ? off : whence == SEEK_CUR ? V.file_pos + off : (int64_t)V.file_len + off;
  if (p < 0 || p > (int64_t)V.file_len)
    return -1;
  V.file_pos = p;
  return p;
}

/* the movie's bytes, from the APK (res/raw/<name>) */
static uint8_t *find_movie(const char *name, size_t *len) {
  char entry[300];
  snprintf(entry, sizeof entry, "res/raw/%s", name);
  uint8_t *p = rr_apk_read(entry, len);
  if (!p)
    debugPrintf("[video] %s: not in the APK\n", entry);
  return p;
}

/* ------------------------------------------------------------ pictures */
/* BT.601 (video range) YUV 4:2:0 -> RGBA, 16 pixels a step */
static void yuv_to_rgba(const AVFrame *f, uint8_t *out, int w, int h) {
  const int16x8_t k74 = vdupq_n_s16(74), k102 = vdupq_n_s16(102), k25 = vdupq_n_s16(25), k52 = vdupq_n_s16(52),
                  k129 = vdupq_n_s16(129), k16 = vdupq_n_s16(16), k128 = vdupq_n_s16(128);
  for (int y = 0; y < h; y++) {
    const uint8_t *py = f->data[0] + (size_t)y * f->linesize[0];
    const uint8_t *pu = f->data[1] + (size_t)(y / 2) * f->linesize[1];
    const uint8_t *pv = f->data[2] + (size_t)(y / 2) * f->linesize[2];
    uint8_t *d = out + (size_t)y * w * 4;
    int x = 0;
    for (; x + 16 <= w; x += 16) {
      const uint8x16_t yy = vld1q_u8(py + x);
      const uint8x8_t uu = vld1_u8(pu + x / 2), vv = vld1_u8(pv + x / 2);
      const uint8x8x2_t u2 = vzip_u8(uu, uu), v2 = vzip_u8(vv, vv);
      uint8x16x4_t px;
      for (int half = 0; half < 2; half++) {
        const uint8x8_t y8 = half ? vget_high_u8(yy) : vget_low_u8(yy);
        const int16x8_t c = vmulq_s16(vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(y8)), k16), k74);
        const int16x8_t d_ = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(u2.val[half])), k128);
        const int16x8_t e = vsubq_s16(vreinterpretq_s16_u16(vmovl_u8(v2.val[half])), k128);
        const int16x8_t r = vqaddq_s16(c, vmulq_s16(e, k102));
        const int16x8_t g = vqsubq_s16(vqsubq_s16(c, vmulq_s16(d_, k25)), vmulq_s16(e, k52));
        const int16x8_t b = vqaddq_s16(c, vmulq_s16(d_, k129));
        const uint8x8_t r8 = vqrshrun_n_s16(r, 6), g8 = vqrshrun_n_s16(g, 6), b8 = vqrshrun_n_s16(b, 6);
        if (half) {
          px.val[0] = vcombine_u8(vget_low_u8(px.val[0]), r8);
          px.val[1] = vcombine_u8(vget_low_u8(px.val[1]), g8);
          px.val[2] = vcombine_u8(vget_low_u8(px.val[2]), b8);
        } else {
          px.val[0] = vcombine_u8(r8, r8);
          px.val[1] = vcombine_u8(g8, g8);
          px.val[2] = vcombine_u8(b8, b8);
        }
      }
      px.val[3] = vdupq_n_u8(255);
      vst4q_u8(d + x * 4, px);
    }
    for (; x < w; x++) {
      const int c = (py[x] - 16) * 74, du = pu[x / 2] - 128, ev = pv[x / 2] - 128;
      int r = (c + 102 * ev + 32) >> 6, g = (c - 25 * du - 52 * ev + 32) >> 6, b = (c + 129 * du + 32) >> 6;
      d[x * 4 + 0] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
      d[x * 4 + 1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
      d[x * 4 + 2] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
      d[x * 4 + 3] = 255;
    }
  }
}

static void put_picture(const AVFrame *f) {
  if (f->format != AV_PIX_FMT_YUV420P || f->width != V.w || f->height != V.h)
    return;
  int slot = -1;
  while (!V.stop) {
    mutexLock(&V.lock);
    for (int i = 0; i < NSLOT && slot < 0; i++)
      if (!V.ready[i] && i != V.shown)
        slot = i;
    mutexUnlock(&V.lock);
    if (slot >= 0)
      break;
    svcSleepThread(3000000ll);
  }
  if (slot < 0)
    return;
  yuv_to_rgba(f, V.rgba[slot], V.w, V.h);
  const int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
  mutexLock(&V.lock);
  V.pts[slot] = ts == AV_NOPTS_VALUE ? 0 : (double)ts * V.vtb;
  V.ready[slot] = 1;
  mutexUnlock(&V.lock);
}

/* ------------------------------------------------------------ sound */
static void put_sound(const AVFrame *f) {
  if (!V.pcm || f->nb_samples <= 0)
    return;
  const int ch = f->ch_layout.nb_channels;
  size_t n = (size_t)f->nb_samples;
  if (!V.pcm_frames) {
    const int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
    V.apts0 = ts == AV_NOPTS_VALUE ? 0 : (double)ts * V.atb;
  }
  mutexLock(&V.lock);
  if (V.pcm_frames + n > V.pcm_cap)
    n = V.pcm_cap - V.pcm_frames;
  int16_t *d = V.pcm + V.pcm_frames * 2;
  mutexUnlock(&V.lock);
  for (size_t i = 0; i < n; i++)
    for (int c = 0; c < 2; c++) {
      const int k = c < ch ? c : 0;
      float s;
      switch (f->format) {
      case AV_SAMPLE_FMT_FLTP: s = ((const float *)f->extended_data[k])[i]; break;
      case AV_SAMPLE_FMT_FLT: s = ((const float *)f->extended_data[0])[i * ch + k]; break;
      case AV_SAMPLE_FMT_S16P: s = ((const int16_t *)f->extended_data[k])[i] / 32768.0f; break;
      case AV_SAMPLE_FMT_S16: s = ((const int16_t *)f->extended_data[0])[i * ch + k] / 32768.0f; break;
      default: s = 0; break;
      }
      int v = (int)(s * 32767.0f);
      d[i * 2 + c] = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
    }
  mutexLock(&V.lock);
  V.pcm_frames += n;
  mutexUnlock(&V.lock);
}

/* The movie's clock: the runtime's monotonic time, which leaves out the HOME
 * menu, sleep and every freeze of the process. On the system tick a movie
 * left for the HOME menu raced through the time it was away when it came back. */
static double now_s(void) { return (double)(dcr_monotonic_ns() - V.t0) / 1e9; }

/* Into a buffer of audout (48 kHz stereo s16), from sound_thread: the
 * sound due when this buffer is heard -- after the buffers queued before it
 * (2.5 on average), and the picture drawn now is seen a frame or two after its
 * draw. The first buffer starts there, the rest follow on; if they come apart
 * by more than 60 ms it starts there again. Sound not decoded is silence. */
static void rr_video_mix(int16_t *out, int frames, int out_rate, float gain) {
  if (!V.audio_go || !V.pcm || V.arate <= 0)
    return;
  mutexLock(&V.lock);
  if (!V.audio_go || !V.pcm) { /* closed meanwhile */
    mutexUnlock(&V.lock);
    return;
  }
  const double step = (double)V.arate / (double)out_rate;
  const double ahead = 2.5 * frames / out_rate - 1.5 / 60.0;
  const double want = (now_s() + ahead - V.apts0) * V.arate;
  if (!V.amixed || fabs(V.apos - want) > 0.06 * V.arate) {
    if (V.amixed && V.resyncs++ < 8)
      debugPrintf("[video] sound %.0f ms off the pictures: back in step\n", (V.apos - want) * 1000.0 / V.arate);
    V.apos = want;
    V.amixed = 1;
  }
  const double have = (double)V.pcm_frames;
  for (int i = 0; i < frames; i++, V.apos += step) {
    if (V.apos < 0 || V.apos + 1 >= have)
      continue;
    const int i0 = (int)V.apos;
    const double t = V.apos - i0;
    for (int c = 0; c < 2; c++) {
      const double s = V.pcm[i0 * 2 + c] * (1 - t) + V.pcm[(i0 + 1) * 2 + c] * t;
      int v = out[i * 2 + c] + (int)(s * gain);
      out[i * 2 + c] = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
    }
  }
  mutexUnlock(&V.lock);
}

/* While the movie plays the game's OpenSL output is paused and this thread
 * alone submits to audout (one thread submits). */
static Thread g_snd_thread;
static volatile int g_snd_run, g_snd_on;
static int16_t g_snd_buf[RT_AUDOUT_FRAMES * 2];

static void sound_thread(void *arg) {
  (void)arg;
  while (g_snd_run) {
    memset(g_snd_buf, 0, sizeof g_snd_buf);
    rr_video_mix(g_snd_buf, RT_AUDOUT_FRAMES, (int)rt_audout_rate(), 1.0f);
    if (rt_audout_submit(g_snd_buf) < 0)
      svcSleepThread(10000000ll);
  }
}

static void sound_start(void) {
  if (!V.adec)
    return;
  dcr_audio_pause(1);
  svcSleepThread(150000000ll); /* the OpenSL thread's buffer in flight */
  rt_audout_open();
  g_snd_run = 1;
  if (R_FAILED(threadCreate(&g_snd_thread, sound_thread, NULL, NULL, 0x10000, 0x29, -2)) ||
      R_FAILED(threadStart(&g_snd_thread))) {
    debugPrintf("[video] no thread for the sound\n");
    g_snd_run = 0;
    dcr_audio_pause(0);
    return;
  }
  g_snd_on = 1;
}

static void sound_stop(void) {
  if (!g_snd_on)
    return;
  g_snd_run = 0;
  threadWaitForExit(&g_snd_thread);
  threadClose(&g_snd_thread);
  g_snd_on = 0;
  dcr_audio_pause(0);
}

/* ------------------------------------------------------------ decoding */
static void only_stream(int keep) {
  for (unsigned i = 0; i < V.fmt->nb_streams; i++)
    V.fmt->streams[i]->discard = (int)i == keep ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
}

/* All of the sound, then back to the start for the pictures. 0, or -1: the
 * pictures cannot be read now. */
static int decode_sound(AVPacket *pkt, AVFrame *fr) {
  const u64 t = armGetSystemTick();
  only_stream(V.as);
  while (!V.stop && av_read_frame(V.fmt, pkt) >= 0) {
    if (pkt->stream_index == V.as && avcodec_send_packet(V.adec, pkt) >= 0)
      while (avcodec_receive_frame(V.adec, fr) == 0)
        put_sound(fr);
    av_packet_unref(pkt);
  }
  avcodec_send_packet(V.adec, NULL);
  while (avcodec_receive_frame(V.adec, fr) == 0)
    put_sound(fr);
  if (V.adec->codec_id == AV_CODEC_ID_AAC)
    V.apts0 -= (double)AAC_PRIMING / V.arate;
  only_stream(V.vs);
  const int r = av_seek_frame(V.fmt, V.vs, 0, AVSEEK_FLAG_BACKWARD);
  debugPrintf("[video] the sound first: %.2f s in %.0f ms (frame 0 at %.3f s); back to the start: %s\n",
              (double)V.pcm_frames / V.arate, (double)armTicksToNs(armGetSystemTick() - t) / 1e6, V.apts0,
              r >= 0 ? "ok" : av_err2str(r));
  return r >= 0 ? 0 : -1;
}

static void decode_thread(void *arg) {
  (void)arg;
  AVPacket *pkt = av_packet_alloc();
  AVFrame *fr = av_frame_alloc();
  int got_video = 0;
  if (pkt && fr && V.adec && decode_sound(pkt, fr) < 0)
    V.stop = 1;
  while (pkt && fr && !V.stop) {
    const int r = av_read_frame(V.fmt, pkt);
    if (r < 0) { /* the end: what the decoder holds */
      avcodec_send_packet(V.vdec, NULL);
      while (!V.stop && avcodec_receive_frame(V.vdec, fr) == 0)
        put_picture(fr), got_video++;
      break;
    }
    if (pkt->stream_index == V.vs && avcodec_send_packet(V.vdec, pkt) >= 0)
      while (!V.stop && avcodec_receive_frame(V.vdec, fr) == 0)
        put_picture(fr), got_video++;
    av_packet_unref(pkt);
  }
  av_frame_free(&fr);
  av_packet_free(&pkt);
  debugPrintf("[video] decoded %d pictures, %u sound frames%s\n", got_video, (unsigned)V.pcm_frames,
              V.stop ? " (stopped)" : "");
  V.eof = 1;
}

static void close_all(void) {
  V.stop = 1;
  sound_stop();
  if (V.thread_on) {
    threadWaitForExit(&V.thread);
    threadClose(&V.thread);
    V.thread_on = 0;
  }
  mutexLock(&V.lock);
  V.audio_go = 0;
  mutexUnlock(&V.lock);
  avcodec_free_context(&V.vdec);
  avcodec_free_context(&V.adec);
  if (V.fmt)
    avformat_close_input(&V.fmt);
  if (V.io) {
    av_freep(&V.io->buffer);
    avio_context_free(&V.io);
  }
  for (int i = 0; i < NSLOT; i++) {
    free(V.rgba[i]);
    V.rgba[i] = NULL;
    V.ready[i] = 0;
  }
  free(V.pcm);
  V.pcm = NULL;
  free(V.file);
  V.file = NULL;
  if (V.playing)
    dcr_boost_hold(0);
  V.open = V.playing = 0;
  V.shown = -1;
  V.vs = V.as = -1;
}

static AVCodecContext *open_decoder(AVStream *st) {
  const AVCodec *c = avcodec_find_decoder(st->codecpar->codec_id);
  AVCodecContext *ctx = c ? avcodec_alloc_context3(c) : NULL;
  if (!ctx || avcodec_parameters_to_context(ctx, st->codecpar) < 0 || avcodec_open2(ctx, c, NULL) < 0) {
    avcodec_free_context(&ctx);
    return NULL;
  }
  return ctx;
}

static int open_movie(const char *name) {
  if (V.open)
    close_all();
  mutexInit(&V.lock);
  V.stop = V.skip = V.eof = 0;
  V.finished = V.started = 0;
  V.apos = V.apts0 = 0;
  V.amixed = V.resyncs = 0;
  V.pcm_frames = 0;
  V.file = find_movie(name, &V.file_len);
  if (!V.file)
    return 0;
  V.file_pos = 0;
  av_log_set_level(AV_LOG_ERROR);
  unsigned char *buf = av_malloc(32768);
  V.io = buf ? avio_alloc_context(buf, 32768, 0, NULL, io_read, NULL, io_seek) : NULL;
  V.fmt = avformat_alloc_context();
  if (!V.io || !V.fmt) {
    close_all();
    return 0;
  }
  V.fmt->pb = V.io;
  if (avformat_open_input(&V.fmt, NULL, NULL, NULL) < 0 || avformat_find_stream_info(V.fmt, NULL) < 0) {
    debugPrintf("[video] %s: not a video FFmpeg reads here\n", name);
    close_all();
    return 0;
  }
  V.vs = av_find_best_stream(V.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
  V.as = av_find_best_stream(V.fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
  if (V.vs >= 0)
    V.vdec = open_decoder(V.fmt->streams[V.vs]);
  if (V.as >= 0)
    V.adec = open_decoder(V.fmt->streams[V.as]);
  if (!V.vdec) {
    debugPrintf("[video] %s: no picture decoder for it\n", name);
    close_all();
    return 0;
  }
  V.w = V.vdec->width;
  V.h = V.vdec->height;
  V.vtb = av_q2d(V.fmt->streams[V.vs]->time_base);
  for (int i = 0; i < NSLOT; i++)
    if (!(V.rgba[i] = memalign(64, (size_t)V.w * V.h * 4))) {
      close_all();
      return 0;
    }
  if (V.adec) {
    V.arate = V.adec->sample_rate;
    V.atb = av_q2d(V.fmt->streams[V.as]->time_base);
    const double secs = V.fmt->duration > 0 ? (double)V.fmt->duration / AV_TIME_BASE : 60.0;
    V.pcm_cap = (size_t)((secs + 2.0) * V.arate);
    V.pcm = malloc(V.pcm_cap * 4);
  }
  V.open = 1;
  debugPrintf("[video] %s: %dx%d %s, %s, %.1f s\n", name, V.w, V.h, avcodec_get_name(V.vdec->codec_id),
              V.adec ? avcodec_get_name(V.adec->codec_id) : "no sound",
              V.fmt->duration > 0 ? (double)V.fmt->duration / AV_TIME_BASE : 0.0);
  return 1;
}

/* ------------------------------------------------------------ the interface */
/* GLMediaPlayer.loadMovie(name), on the game's thread: only noted; the frame
 * loop starts it after the frame. */
void rr_video_request(const char *name) {
  snprintf(g_pending, sizeof g_pending, "%s", name ? name : "");
  debugPrintf("[video] the game asks for %s\n", g_pending);
}

int rr_video_pending(void) { return g_pending[0] != 0; }

/* Open the pending movie and start it: 1 playing, 0 not (the game goes on). */
int rr_video_begin(void) {
  char name[256];
  snprintf(name, sizeof name, "%s", g_pending);
  g_pending[0] = 0;
  if (!open_movie(name))
    return 0;
  V.stop = 0;
  /* a core of its own, as the game's threads: the decoder runs ahead */
  if (R_FAILED(threadCreate(&V.thread, decode_thread, NULL, NULL, 0x40000, 0x2C, -2)) ||
      R_FAILED(threadStart(&V.thread))) {
    debugPrintf("[video] no thread for the decoder\n");
    close_all();
    return 0;
  }
  V.thread_on = 1;
  V.playing = 1;
  dcr_boost_hold(1);
  sound_start();
  return 1;
}

int rr_video_active(void) { return V.playing; }

void rr_video_skip(void) {
  if (V.playing && !V.skip) {
    V.skip = 1;
    debugPrintf("[video] skipped\n");
  }
}

void rr_video_end(void) {
  if (V.open)
    close_all();
}

/* ------------------------------------------------------------ drawing */
typedef void (*t_geti)(GLenum, GLint *);
typedef void (*t_bind)(GLenum, GLuint);
typedef void (*t_active)(GLenum);
typedef void (*t_gen)(GLsizei, GLuint *);
typedef void (*t_teximage)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
typedef void (*t_texsub)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
typedef void (*t_texparami)(GLenum, GLenum, GLint);
typedef void (*t_pixelstorei)(GLenum, GLint);
typedef GLenum (*t_geterror)(void);
typedef void (*t_clear)(GLbitfield);
typedef void (*t_clearcolor)(GLfloat, GLfloat, GLfloat, GLfloat);

static struct {
  t_geti GetIntegerv;
  t_bind BindTexture;
  t_active ActiveTexture;
  t_gen GenTextures;
  t_teximage TexImage2D;
  t_texsub TexSubImage2D;
  t_texparami TexParameteri;
  t_pixelstorei PixelStorei;
  t_geterror GetError;
  t_clear Clear;
  t_clearcolor ClearColor;
} G;
static GLuint g_tex;
static int g_tex_w, g_tex_h;
static int g_gl;      /* 0 not looked up, 1 ready, -1 unavailable */

/* ------------------------------------------------------------ OpenGL ES 2 */
/* The game's context is OpenGL ES 2 (glitch's shader driver): the picture is
 * a textured quad drawn by a program of its own, fitted to the window with
 * its aspect kept. Everything it changes is read first and put back after:
 * glitch keeps its own copy of the GL state and does not ask GL again. */
typedef GLuint (*t_createshader)(GLenum);
typedef void (*t_shadersource)(GLuint, GLsizei, const char *const *, const GLint *);
typedef void (*t_shaderi)(GLuint);
typedef GLuint (*t_createprogram)(void);
typedef void (*t_attach)(GLuint, GLuint);
typedef void (*t_bindattrib)(GLuint, GLuint, const char *);
typedef void (*t_getprogiv)(GLuint, GLenum, GLint *);
typedef GLint (*t_getuniform)(GLuint, const char *);
typedef void (*t_uniform1i)(GLint, GLint);
typedef void (*t_attribiv)(GLuint, GLenum, GLint *);
typedef void (*t_attribptrv)(GLuint, GLenum, void **);
typedef void (*t_attribptr)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
typedef void (*t_attrib_onoff)(GLuint);
typedef void (*t_bindbuf)(GLenum, GLuint);
typedef void (*t_cap)(GLenum);
typedef GLboolean (*t_isenabled)(GLenum);
typedef void (*t_viewport)(GLint, GLint, GLsizei, GLsizei);
typedef void (*t_drawarrays)(GLenum, GLint, GLsizei);
typedef void (*t_colormask)(GLboolean, GLboolean, GLboolean, GLboolean);
typedef void (*t_getf)(GLenum, GLfloat *);

static struct {
  t_createshader CreateShader;
  t_shadersource ShaderSource;
  t_shaderi CompileShader;
  t_createprogram CreateProgram;
  t_attach AttachShader;
  t_bindattrib BindAttribLocation;
  t_shaderi LinkProgram;
  t_shaderi UseProgram;
  t_getprogiv GetProgramiv;
  t_getuniform GetUniformLocation;
  t_uniform1i Uniform1i;
  t_attribiv GetVertexAttribiv;
  t_attribptrv GetVertexAttribPointerv;
  t_attribptr VertexAttribPointer;
  t_attrib_onoff EnableVertexAttribArray, DisableVertexAttribArray;
  t_bindbuf BindBuffer, BindFramebuffer;
  t_cap Enable, Disable;
  t_isenabled IsEnabled;
  t_viewport Viewport;
  t_drawarrays DrawArrays;
  t_colormask ColorMask;
  t_getf GetFloatv;
  GLuint prog;
  GLint u_tex;
} E;

#define LE(name) (E.name = (void *)dcr_gl_lookup("gl" #name))
static int es2_setup(void) {
  LE(CreateShader), LE(ShaderSource), LE(CompileShader), LE(CreateProgram), LE(AttachShader);
  LE(BindAttribLocation), LE(LinkProgram), LE(UseProgram), LE(GetProgramiv), LE(GetUniformLocation), LE(Uniform1i);
  LE(GetVertexAttribiv), LE(GetVertexAttribPointerv), LE(VertexAttribPointer), LE(EnableVertexAttribArray);
  LE(DisableVertexAttribArray), LE(BindBuffer), LE(BindFramebuffer), LE(Enable), LE(Disable), LE(IsEnabled);
  LE(Viewport), LE(DrawArrays), LE(ColorMask), LE(GetFloatv);
  void **p = (void **)&E;
  for (unsigned i = 0; i < offsetof(__typeof__(E), prog) / sizeof(void *); i++)
    if (!p[i]) {
      debugPrintf("[video] the GL driver lacks an OpenGL ES 2 call (%u): no pictures\n", i);
      return -1;
    }
  static const char *vs = "attribute vec2 p;\n"
                          "varying vec2 uv;\n"
                          "void main() { uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5); gl_Position = vec4(p, 0.0, 1.0); }\n";
  static const char *fs = "precision mediump float;\n"
                          "varying vec2 uv;\n"
                          "uniform sampler2D t;\n"
                          "void main() { gl_FragColor = vec4(texture2D(t, uv).rgb, 1.0); }\n";
  const GLuint v = E.CreateShader(0x8B31), f = E.CreateShader(0x8B30);
  E.ShaderSource(v, 1, &vs, NULL);
  E.CompileShader(v);
  E.ShaderSource(f, 1, &fs, NULL);
  E.CompileShader(f);
  E.prog = E.CreateProgram();
  E.AttachShader(E.prog, v);
  E.AttachShader(E.prog, f);
  E.BindAttribLocation(E.prog, 0, "p");
  E.LinkProgram(E.prog);
  GLint ok = 0;
  E.GetProgramiv(E.prog, 0x8B82 /*LINK_STATUS*/, &ok);
  if (!ok) {
    debugPrintf("[video] the picture program does not link: no pictures\n");
    return -1;
  }
  E.u_tex = E.GetUniformLocation(E.prog, "t");
  return 1;
}

/* the window black, the picture over it (aspect kept), the state put back */
static void es2_draw(GLuint tex, int vw, int vh, int pw, int ph) {
  static const GLenum caps[] = {GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST, GL_CULL_FACE, GL_BLEND};
  GLboolean on[sizeof caps / sizeof caps[0]];
  GLint prog = 0, abuf = 0, fbo = 0, vp[4] = {0, 0, 0, 0}, mask[4] = {1, 1, 1, 1}, bound = 0, active = GL_TEXTURE0;
  GLint a_on = 0, a_size = 4, a_type = GL_FLOAT, a_norm = 0, a_stride = 0, a_buf = 0;
  GLfloat clear[4] = {0, 0, 0, 0};
  void *a_ptr = NULL;
  G.GetIntegerv(0x8B8D /*CURRENT_PROGRAM*/, &prog);
  G.GetIntegerv(0x8894 /*ARRAY_BUFFER_BINDING*/, &abuf);
  G.GetIntegerv(0x8CA6 /*FRAMEBUFFER_BINDING*/, &fbo);
  G.GetIntegerv(GL_VIEWPORT, vp);
  G.GetIntegerv(GL_COLOR_WRITEMASK, mask);
  G.GetIntegerv(GL_ACTIVE_TEXTURE, &active);
  E.GetFloatv(GL_COLOR_CLEAR_VALUE, clear);
  E.GetVertexAttribiv(0, 0x8622 /*ENABLED*/, &a_on);
  E.GetVertexAttribiv(0, 0x8623 /*SIZE*/, &a_size);
  E.GetVertexAttribiv(0, 0x8625 /*TYPE*/, &a_type);
  E.GetVertexAttribiv(0, 0x886A /*NORMALIZED*/, &a_norm);
  E.GetVertexAttribiv(0, 0x8624 /*STRIDE*/, &a_stride);
  E.GetVertexAttribiv(0, 0x889F /*BUFFER_BINDING*/, &a_buf);
  E.GetVertexAttribPointerv(0, 0x8645 /*POINTER*/, &a_ptr);
  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++)
    on[i] = E.IsEnabled(caps[i]);
  G.ActiveTexture(GL_TEXTURE0);
  G.GetIntegerv(GL_TEXTURE_BINDING_2D, &bound);

  E.BindFramebuffer(0x8D40 /*FRAMEBUFFER*/, 0);
  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++)
    E.Disable(caps[i]);
  E.ColorMask(1, 1, 1, 1);
  E.Viewport(0, 0, vw, vh);
  G.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  G.Clear(GL_COLOR_BUFFER_BIT);
  if (tex) {
    int dw = vw, dh = (int)((int64_t)vw * ph / pw);
    if (dh > vh)
      dh = vh, dw = (int)((int64_t)vh * pw / ph);
    E.Viewport((vw - dw) / 2, (vh - dh) / 2, dw, dh);
    E.UseProgram(E.prog);
    G.BindTexture(GL_TEXTURE_2D, tex);
    E.Uniform1i(E.u_tex, 0);
    E.BindBuffer(0x8892 /*ARRAY_BUFFER*/, 0);
    static const GLfloat quad[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
    E.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    E.EnableVertexAttribArray(0);
    E.DrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  E.BindBuffer(0x8892, (GLuint)a_buf);
  E.VertexAttribPointer(0, a_size, (GLenum)a_type, (GLboolean)a_norm, a_stride, a_ptr);
  if (a_on)
    E.EnableVertexAttribArray(0);
  else
    E.DisableVertexAttribArray(0);
  E.BindBuffer(0x8892, (GLuint)abuf);
  E.UseProgram((GLuint)prog);
  G.BindTexture(GL_TEXTURE_2D, (GLuint)bound);
  G.ActiveTexture((GLenum)active);
  for (unsigned i = 0; i < sizeof caps / sizeof caps[0]; i++) {
    if (on[i])
      E.Enable(caps[i]);
    else
      E.Disable(caps[i]);
  }
  E.ColorMask((GLboolean)mask[0], (GLboolean)mask[1], (GLboolean)mask[2], (GLboolean)mask[3]);
  G.ClearColor(clear[0], clear[1], clear[2], clear[3]);
  E.Viewport(vp[0], vp[1], vp[2], vp[3]);
  E.BindFramebuffer(0x8D40, (GLuint)fbo);
}

#define L(name) (G.name = (void *)dcr_gl_lookup("gl" #name))
static int gl_setup(void) {
  L(GetIntegerv), L(BindTexture), L(ActiveTexture), L(GenTextures), L(TexImage2D);
  L(TexSubImage2D), L(TexParameteri), L(PixelStorei), L(GetError), L(Clear), L(ClearColor);
  if (!G.GetIntegerv || !G.BindTexture || !G.GenTextures || !G.TexImage2D || !G.TexSubImage2D || !G.TexParameteri ||
      !G.PixelStorei || !G.GetError || !G.Clear || !G.ClearColor || !G.ActiveTexture) {
    debugPrintf("[video] the GL driver lacks a basic call: no pictures\n");
    return -1;
  }
  return es2_setup();
}

static void finish(const char *why) {
  if (!V.playing)
    return;
  V.playing = 0;
  V.finished = 1;
  dcr_boost_hold(0);
  debugPrintf("[video] ended (%s)\n", why);
}

/* Once a frame while it plays, on the engine's thread, before the swap: the
 * picture due, over the whole window. Ends the movie when it is over or
 * skipped. */
void rr_video_draw(void) {
  if (!V.playing)
    return;
  if (V.skip) {
    finish("skipped");
    return;
  }
  if (!g_gl)
    g_gl = gl_setup();
  if (g_gl < 0) {
    finish("no GL");
    return;
  }

  /* the picture due: the newest one ready whose time has come (the clock
   * starts with the first) */
  mutexLock(&V.lock);
  int due = -1;
  if (!V.started) {
    double first = 1e9;
    for (int i = 0; i < NSLOT; i++)
      if (V.ready[i] && V.pts[i] < first)
        first = V.pts[i], due = i;
    if (due >= 0) {
      V.started = 1;
      V.t0 = dcr_monotonic_ns() - (u64)(first * 1e9);
      V.audio_go = 1;
    }
  } else {
    const double t = now_s();
    for (int i = 0; i < NSLOT; i++)
      if (V.ready[i] && V.pts[i] <= t && (due < 0 || V.pts[i] > V.pts[due]))
        due = i;
  }
  const int nothing = !V.started && due < 0 && V.eof;
  int any_left = 0;
  if (due >= 0) {
    for (int i = 0; i < NSLOT; i++) /* the ones it passed are done with */
      if (V.ready[i] && i != due && V.pts[i] < V.pts[due])
        V.ready[i] = 0;
    if (V.shown >= 0 && V.shown != due)
      V.ready[V.shown] = 0;
  }
  for (int i = 0; i < NSLOT; i++)
    any_left |= V.ready[i] && i != due && i != V.shown;
  mutexUnlock(&V.lock);
  if (nothing) {
    finish("no pictures");
    return;
  }

  if (due >= 0 && due != V.shown) { /* into the texture */
    GLint bound = 0, align = 4, active = GL_TEXTURE0;
    if (G.ActiveTexture) {
      G.GetIntegerv(GL_ACTIVE_TEXTURE, &active);
      G.ActiveTexture(GL_TEXTURE0);
    }
    G.GetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    G.GetIntegerv(GL_UNPACK_ALIGNMENT, &align);
    while (G.GetError() != GL_NO_ERROR)
      ;
    if (!g_tex) {
      G.GenTextures(1, &g_tex);
      G.BindTexture(GL_TEXTURE_2D, g_tex);
      G.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      G.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      G.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      G.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    G.BindTexture(GL_TEXTURE_2D, g_tex);
    G.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (g_tex_w != V.w || g_tex_h != V.h) {
      G.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, V.w, V.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, V.rgba[due]);
      const GLenum err = G.GetError();
      debugPrintf("[video] texture %dx%d (texture %u): GL error 0x%x\n", V.w, V.h, g_tex, (unsigned)err);
      g_tex_w = V.w, g_tex_h = V.h;
    } else {
      G.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, V.w, V.h, GL_RGBA, GL_UNSIGNED_BYTE, V.rgba[due]);
    }
    G.PixelStorei(GL_UNPACK_ALIGNMENT, align);
    G.BindTexture(GL_TEXTURE_2D, (GLuint)bound);
    if (G.ActiveTexture)
      G.ActiveTexture((GLenum)active);
    V.shown = due;
    V.shown_pts = V.pts[due];
  }
  /* the game is paused behind it: a black frame under the first picture */
  {
    int vw, vh;
    dcr_window_size(&vw, &vh);
    es2_draw(V.shown >= 0 ? g_tex : 0, vw, vh, V.w, V.h);
  }

  /* the end: everything decoded and shown, and the last picture's time
   * (a frame) past */
  if (V.eof && !any_left && V.started && now_s() > V.shown_pts + 0.1)
    finish("the end");
}

/* The runtime's hook, on the engine's thread before every swap: the movie
 * starts, is drawn over the splash, is skipped (a button or a new touch) and
 * ends here; then the splash goes on. */
static PadState g_vpad;
static int g_vpad_ready, g_touching;

void port_gl_before_swap(void) {
  if (!V.playing && rr_video_pending()) {
    if (!g_vpad_ready) {
      padInitializeDefault(&g_vpad);
      g_vpad_ready = 1;
    }
    padUpdate(&g_vpad);
    HidTouchScreenState st = {0};
    g_touching = hidGetTouchScreenStates(&st, 1) ? st.count : 0;
    if (!rr_video_begin()) {
      rr_java_continue();
      return;
    }
    rr_input_block(1); /* its buttons skip it, the game sees none */
  }
  if (!V.playing && !V.open)
    return;
  if (V.playing) {
    padUpdate(&g_vpad);
    if (padGetButtonsDown(&g_vpad))
      rr_video_skip();
    HidTouchScreenState st = {0};
    if (hidGetTouchScreenStates(&st, 1)) {
      if (st.count > g_touching)
        rr_video_skip();
      g_touching = st.count;
    }
    rr_video_draw();
  }
  if (!V.playing) { /* over: what is left of it goes, the splash goes on */
    rr_input_block(0); /* the skipping button is not the game's */
    rr_video_end();
    rr_java_continue();
  }
}

#endif /* DCR_VIDEO */
