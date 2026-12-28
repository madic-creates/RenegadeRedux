/*
**	Command & Conquer Renegade(tm)
**	Copyright 2026 OpenW3D.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// moviehd: the movie half of the HD cutscenes (BinkMovie/hdmovie.h). setup/hd/make_movies.py runs it on the player's PC
// with the FFmpeg DLLs the game ships (LGPL, FFmpeg's own codecs only), so nothing but this program is needed:
//
//   moviehd info <movie>                           prints "<width> <height> <fps num> <fps den> <frames>"
//   moviehd decode <movie>                         writes every picture as raw RGB24 to stdout
//   moviehd encode <movie> <out> <width> <height> [quality]
//                                                  reads raw RGB24 pictures of that size from stdin and writes a
//                                                  Matroska file: MPEG-4 video (quality 1..31, default 2, lower is
//                                                  better) at the movie's frame rate, the movie's sound as FLAC, cut
//                                                  to the length of the pictures
//
// Exit code 0 on success; errors go to stderr.

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
	int Fail(const char *what, int err = 0)
	{
		if (err != 0) {
			char text[AV_ERROR_MAX_STRING_SIZE] = {};
			av_strerror(err, text, sizeof(text));
			std::fprintf(stderr, "moviehd: %s: %s\n", what, text);
		} else {
			std::fprintf(stderr, "moviehd: %s\n", what);
		}
		return 1;
	}

	// An opened movie with a decoder for its video and (if any) its sound.
	struct Source
	{
		AVFormatContext *Fmt = nullptr;
		AVCodecContext *Video = nullptr;
		AVCodecContext *Audio = nullptr;
		int VideoIdx = -1;
		int AudioIdx = -1;

		~Source()
		{
			avcodec_free_context(&Video);
			avcodec_free_context(&Audio);
			avformat_close_input(&Fmt);
		}

		static AVCodecContext *Open_Decoder(AVStream *st)
		{
			const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
			if (codec == nullptr) {
				return nullptr;
			}
			AVCodecContext *ctx = avcodec_alloc_context3(codec);
			if (ctx == nullptr || avcodec_parameters_to_context(ctx, st->codecpar) < 0 || avcodec_open2(ctx, codec, nullptr) < 0) {
				avcodec_free_context(&ctx);
				return nullptr;
			}
			ctx->pkt_timebase = st->time_base;
			return ctx;
		}

		int Open(const char *path, bool audio)
		{
			int err = avformat_open_input(&Fmt, path, nullptr, nullptr);
			if (err < 0) {
				return Fail(path, err);
			}
			if ((err = avformat_find_stream_info(Fmt, nullptr)) < 0) {
				return Fail("stream info", err);
			}
			VideoIdx = av_find_best_stream(Fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
			if (VideoIdx < 0 || (Video = Open_Decoder(Fmt->streams[VideoIdx])) == nullptr) {
				return Fail("no video decoder");
			}
			if (audio) {
				AudioIdx = av_find_best_stream(Fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
				if (AudioIdx >= 0 && (Audio = Open_Decoder(Fmt->streams[AudioIdx])) == nullptr) {
					return Fail("no audio decoder");
				}
			}
			return 0;
		}

		AVRational Frame_Rate() const
		{
			AVRational r = Fmt->streams[VideoIdx]->avg_frame_rate;
			if (r.num <= 0 || r.den <= 0) {
				r = Fmt->streams[VideoIdx]->r_frame_rate;
			}
			if (r.num <= 0 || r.den <= 0) {
				r = AVRational{15, 1};
			}
			return r;
		}

		// Reads packets and calls on_video / on_audio for every decoded frame until the end (flushes the decoders).
		template <typename V, typename A>
		int Decode_All(V on_video, A on_audio)
		{
			AVPacket *pkt = av_packet_alloc();
			AVFrame *frame = av_frame_alloc();
			int result = 0;
			auto drain = [&](AVCodecContext *ctx, bool video) -> int {
				for (;;) {
					const int r = avcodec_receive_frame(ctx, frame);
					if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) {
						return 0;
					}
					if (r < 0) {
						return r;
					}
					const int c = video ? on_video(frame) : on_audio(frame);
					av_frame_unref(frame);
					if (c != 0) {
						return c;
					}
				}
			};
			while (result == 0 && av_read_frame(Fmt, pkt) >= 0) {
				AVCodecContext *ctx = pkt->stream_index == VideoIdx ? Video : (pkt->stream_index == AudioIdx ? Audio : nullptr);
				if (ctx != nullptr && avcodec_send_packet(ctx, pkt) >= 0) {
					result = drain(ctx, ctx == Video);
				}
				av_packet_unref(pkt);
			}
			if (result == 0) {
				avcodec_send_packet(Video, nullptr);
				result = drain(Video, true);
			}
			if (result == 0 && Audio != nullptr) {
				avcodec_send_packet(Audio, nullptr);
				result = drain(Audio, false);
			}
			av_frame_free(&frame);
			av_packet_free(&pkt);
			return result;
		}
	};

	bool Write_All(FILE *f, const uint8_t *data, size_t size)
	{
		return std::fwrite(data, 1, size, f) == size;
	}

	bool Read_All(FILE *f, uint8_t *data, size_t size)
	{
		return std::fread(data, 1, size, f) == size;
	}

	int Info(const char *path)
	{
		Source src;
		if (src.Open(path, false) != 0) {
			return 1;
		}
		const AVRational rate = src.Frame_Rate();
		const AVStream *st = src.Fmt->streams[src.VideoIdx];
		long long frames = st->nb_frames;
		if (frames <= 0 && src.Fmt->duration > 0) {
			frames = (long long)(src.Fmt->duration / double(AV_TIME_BASE) * av_q2d(rate) + 0.5);
		}
		std::printf("%d %d %d %d %lld\n", src.Video->width, src.Video->height, rate.num, rate.den, frames);
		return 0;
	}

	int Decode(const char *path)
	{
		Source src;
		if (src.Open(path, false) != 0) {
			return 1;
		}
		const int w = src.Video->width, h = src.Video->height;
		std::vector<uint8_t> rgb(size_t(w) * h * 3);
		SwsContext *sws = nullptr;
		const int r = src.Decode_All(
			[&](AVFrame *frame) -> int {
				sws = sws_getCachedContext(sws, frame->width, frame->height, AVPixelFormat(frame->format), w, h,
					AV_PIX_FMT_RGB24, SWS_BICUBIC, nullptr, nullptr, nullptr);
				if (sws == nullptr) {
					return Fail("no scaler");
				}
				uint8_t *dst[] = { rgb.data() };
				const int stride[] = { w * 3 };
				sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst, stride);
				return Write_All(stdout, rgb.data(), rgb.size()) ? 0 : Fail("stdout closed");
			},
			[](AVFrame *) { return 0; });
		sws_freeContext(sws);
		std::fflush(stdout);
		return r == 0 ? 0 : 1;
	}

	// Output stream with its encoder.
	struct Sink
	{
		AVFormatContext *Fmt = nullptr;
		AVCodecContext *Enc = nullptr;
		AVStream *Stream = nullptr;
	};

	int Open_Encoder(Sink &sink, AVCodecContext *&enc, AVStream *&stream, AVCodecID id, const char *name,
		void (*setup)(AVCodecContext *, void *), void *user, AVDictionary **opts)
	{
		const AVCodec *codec = avcodec_find_encoder(id);
		if (codec == nullptr) {
			return Fail(name);
		}
		enc = avcodec_alloc_context3(codec);
		stream = avformat_new_stream(sink.Fmt, nullptr);
		if (enc == nullptr || stream == nullptr) {
			return Fail("out of memory");
		}
		setup(enc, user);
		if (sink.Fmt->oformat->flags & AVFMT_GLOBALHEADER) {
			enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
		}
		int err = avcodec_open2(enc, codec, opts);
		if (err < 0) {
			return Fail(name, err);
		}
		if ((err = avcodec_parameters_from_context(stream->codecpar, enc)) < 0) {
			return Fail(name, err);
		}
		stream->time_base = enc->time_base;
		return 0;
	}

	struct VideoSetup { int W, H, Quality; AVRational Rate; };
	struct AudioSetup { int Rate, Channels; };

	int Encode(const char *path, const char *out, int w, int h, int quality)
	{
		Source src;
		if (src.Open(path, true) != 0) {
			return 1;
		}
		const AVRational rate = src.Frame_Rate();

		AVFormatContext *fmt = nullptr;
		int err = avformat_alloc_output_context2(&fmt, nullptr, "matroska", out);
		if (err < 0 || fmt == nullptr) {
			return Fail("matroska", err);
		}
		Sink sink;
		sink.Fmt = fmt;
		AVCodecContext *venc = nullptr, *aenc = nullptr;
		AVStream *vst = nullptr, *ast = nullptr;
		SwrContext *swr = nullptr;
		SwsContext *sws = nullptr;
		AVPacket *pkt = av_packet_alloc();
		AVFrame *yuv = av_frame_alloc();
		AVFrame *af = av_frame_alloc();		// sound for the encoder
		AVPacket *apkt = av_packet_alloc();
		std::vector<int16_t> pcm;	// the whole sound, decoded (interleaved, 16 bit); encoded as the pictures arrive
		int result = 1;

		auto cleanup = [&]() {
			av_frame_free(&yuv);
			av_frame_free(&af);
			av_packet_free(&apkt);
			av_packet_free(&pkt);
			sws_freeContext(sws);
			swr_free(&swr);
			avcodec_free_context(&venc);
			avcodec_free_context(&aenc);
			if (fmt != nullptr && !(fmt->oformat->flags & AVFMT_NOFILE)) {
				avio_closep(&fmt->pb);
			}
			avformat_free_context(fmt);
		};

		// Video: MPEG-4 part 2, fixed quantizer, no B-frames (the game's player counts decoded frames), a key frame
		// every 10 seconds.
		VideoSetup vs{ w, h, quality, rate };
		AVDictionary *vopts = nullptr;
		av_dict_set(&vopts, "mbd", "rd", 0);
		av_dict_set(&vopts, "trellis", "1", 0);
		if (Open_Encoder(sink, venc, vst, AV_CODEC_ID_MPEG4, "mpeg4 encoder",
			[](AVCodecContext *c, void *u) {
				const VideoSetup &s = *static_cast<VideoSetup *>(u);
				c->width = s.W;
				c->height = s.H;
				c->pix_fmt = AV_PIX_FMT_YUV420P;
				c->time_base = av_inv_q(s.Rate);
				c->framerate = s.Rate;
				c->gop_size = int(av_q2d(s.Rate) * 10.0 + 0.5);
				c->max_b_frames = 0;
				c->flags |= AV_CODEC_FLAG_QSCALE;
				c->global_quality = FF_QP2LAMBDA * s.Quality;
			}, &vs, &vopts) != 0) {
			av_dict_free(&vopts);
			cleanup();
			return 1;
		}
		av_dict_free(&vopts);
		vst->avg_frame_rate = rate;

		// Sound: FLAC, 16 bit, the movie's rate and channels.
		if (src.Audio != nullptr) {
			AudioSetup as{ src.Audio->sample_rate, src.Audio->ch_layout.nb_channels > 0 ? src.Audio->ch_layout.nb_channels : 2 };
			if (Open_Encoder(sink, aenc, ast, AV_CODEC_ID_FLAC, "flac encoder",
				[](AVCodecContext *c, void *u) {
					const AudioSetup &s = *static_cast<AudioSetup *>(u);
					c->sample_rate = s.Rate;
					av_channel_layout_default(&c->ch_layout, s.Channels);
					c->sample_fmt = AV_SAMPLE_FMT_S16;
					c->time_base = AVRational{1, c->sample_rate};
				}, &as, nullptr) != 0) {
				cleanup();
				return 1;
			}
		}
		if (!(fmt->oformat->flags & AVFMT_NOFILE) && (err = avio_open(&fmt->pb, out, AVIO_FLAG_WRITE)) < 0) {
			cleanup();
			return Fail(out, err);
		}
		if ((err = avformat_write_header(fmt, nullptr)) < 0) {
			cleanup();
			return Fail("header", err);
		}

		// Decode the whole sound first (a few MB); it is encoded and written between the pictures.
		if (aenc != nullptr) {
			AVChannelLayout in_layout{};
			av_channel_layout_copy(&in_layout, &src.Audio->ch_layout);
			if (in_layout.nb_channels == 0) {
				av_channel_layout_default(&in_layout, aenc->ch_layout.nb_channels);
			}
			if (swr_alloc_set_opts2(&swr, &aenc->ch_layout, aenc->sample_fmt, aenc->sample_rate,
					&in_layout, src.Audio->sample_fmt, src.Audio->sample_rate, 0, nullptr) < 0 || swr_init(swr) < 0) {
				av_channel_layout_uninit(&in_layout);
				cleanup();
				return Fail("resampler");
			}
			av_channel_layout_uninit(&in_layout);

			const int channels = aenc->ch_layout.nb_channels;
			const int r = src.Decode_All([](AVFrame *) { return 0; },
				[&](AVFrame *frame) -> int {
					const int out_count = swr_get_out_samples(swr, frame->nb_samples);
					const size_t at = pcm.size();
					pcm.resize(at + size_t(out_count) * channels);
					uint8_t *dst[] = { reinterpret_cast<uint8_t *>(pcm.data() + at) };
					const int got = swr_convert(swr, dst, out_count, const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
					pcm.resize(at + size_t(got > 0 ? got : 0) * channels);
					return 0;
				});
			if (r != 0) {
				cleanup();
				return Fail("decoding the sound");
			}
		}

		// Pictures from stdin.
		yuv->format = AV_PIX_FMT_YUV420P;
		yuv->width = w;
		yuv->height = h;
		if (av_frame_get_buffer(yuv, 0) < 0) {
			cleanup();
			return Fail("out of memory");
		}
		sws = sws_getContext(w, h, AV_PIX_FMT_RGB24, w, h, AV_PIX_FMT_YUV420P, SWS_BICUBIC, nullptr, nullptr, nullptr);
		if (sws == nullptr) {
			cleanup();
			return Fail("no scaler");
		}
		std::vector<uint8_t> rgb(size_t(w) * h * 3);
		int64_t frames = 0;
		const int channels = aenc != nullptr ? aenc->ch_layout.nb_channels : 0;
		const size_t total_samples = channels > 0 ? pcm.size() / channels : 0;
		const int frame_size = aenc != nullptr && aenc->frame_size > 0 ? aenc->frame_size : 4608;
		size_t audio_pos = 0;

		auto write_audio_packets = [&]() -> int {
			for (;;) {
				const int e = avcodec_receive_packet(aenc, apkt);
				if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) {
					return 0;
				}
				if (e < 0) {
					return e;
				}
				apkt->stream_index = ast->index;
				av_packet_rescale_ts(apkt, aenc->time_base, ast->time_base);
				const int w_err = av_interleaved_write_frame(fmt, apkt);
				if (w_err < 0) {
					return w_err;
				}
			}
		};
		// Encodes the sound up to the sample end, in whole encoder frames only (last: the encoder is flushed). The rest
		// after the last whole frame (under 0.11 s at the end of the movie) is left out: a short last FLAC frame still
		// gets a whole frame's length in Matroska. So the sound never runs past the last picture, which matters: the
		// game's player takes the number of pictures from the file's length.
		auto encode_audio_to = [&](size_t end, bool last) -> int {
			if (aenc == nullptr) {
				return 0;
			}
			end = std::min(end, total_samples);
			while (audio_pos + frame_size <= end) {
				const int n = frame_size;
				av_frame_unref(af);
				af->nb_samples = n;
				af->format = aenc->sample_fmt;
				af->sample_rate = aenc->sample_rate;
				av_channel_layout_copy(&af->ch_layout, &aenc->ch_layout);
				if (av_frame_get_buffer(af, 0) < 0) {
					return AVERROR(ENOMEM);
				}
				std::memcpy(af->data[0], pcm.data() + audio_pos * channels, size_t(n) * channels * sizeof(int16_t));
				af->pts = int64_t(audio_pos);
				audio_pos += n;
				int e = avcodec_send_frame(aenc, af);
				if (e < 0 || (e = write_audio_packets()) < 0) {
					return e;
				}
			}
			if (last) {
				avcodec_send_frame(aenc, nullptr);
				return write_audio_packets();
			}
			return 0;
		};
		// The sample at the start of picture n.
		auto sample_of_picture = [&](int64_t n) -> size_t {
			return aenc != nullptr ? size_t(av_rescale_q(n, av_inv_q(rate), AVRational{1, aenc->sample_rate})) : 0;
		};

		auto drain_video = [&]() -> int {
			for (;;) {
				const int e = avcodec_receive_packet(venc, pkt);
				if (e == AVERROR(EAGAIN) || e == AVERROR_EOF) {
					return 0;
				}
				if (e < 0) {
					return e;
				}
				// The sound up to the end of this picture first (pts in pictures, the encoder's time base).
				int w_err = encode_audio_to(sample_of_picture(pkt->pts + 1), false);
				pkt->stream_index = vst->index;
				av_packet_rescale_ts(pkt, venc->time_base, vst->time_base);
				if (w_err < 0) {
					return w_err;
				}
				if ((w_err = av_interleaved_write_frame(fmt, pkt)) < 0) {
					return w_err;
				}
			}
		};

		while (Read_All(stdin, rgb.data(), rgb.size())) {
			if ((err = av_frame_make_writable(yuv)) < 0) {
				break;
			}
			const uint8_t *src_planes[] = { rgb.data() };
			const int src_stride[] = { w * 3 };
			sws_scale(sws, src_planes, src_stride, 0, h, yuv->data, yuv->linesize);
			yuv->pts = frames++;
			if ((err = avcodec_send_frame(venc, yuv)) < 0 || (err = drain_video()) < 0) {
				break;
			}
		}
		if (err >= 0 && frames == 0) {
			cleanup();
			return Fail("no pictures on stdin");
		}
		if (err >= 0) {
			avcodec_send_frame(venc, nullptr);
			err = drain_video();
		}
		if (err >= 0) {
			err = encode_audio_to(sample_of_picture(frames), true);
		}
		if (err >= 0) {
			err = av_write_trailer(fmt);
		}
		if (err < 0) {
			cleanup();
			return Fail("encoding", err);
		}
		result = 0;
		std::fprintf(stderr, "moviehd: %lld pictures, %d x %d, %d/%d fps\n", (long long)frames, w, h, rate.num, rate.den);
		cleanup();
		return result;
	}
}

int main(int argc, char *argv[])
{
#ifdef _WIN32
	_setmode(_fileno(stdout), _O_BINARY);
	_setmode(_fileno(stdin), _O_BINARY);
#endif
	av_log_set_level(AV_LOG_ERROR);
	if (argc == 3 && std::strcmp(argv[1], "info") == 0) {
		return Info(argv[2]);
	}
	if (argc == 3 && std::strcmp(argv[1], "decode") == 0) {
		return Decode(argv[2]);
	}
	if ((argc == 6 || argc == 7) && std::strcmp(argv[1], "encode") == 0) {
		const int w = std::atoi(argv[4]), h = std::atoi(argv[5]);
		const int q = argc == 7 ? std::atoi(argv[6]) : 2;
		if (w <= 0 || h <= 0 || (w % 2) != 0 || (h % 2) != 0 || q < 1 || q > 31) {
			return Fail("encode: width and height must be even and positive, quality 1..31");
		}
		return Encode(argv[2], argv[3], w, h, q);
	}
	std::fprintf(stderr,
		"usage: moviehd info <movie>\n"
		"       moviehd decode <movie>              (raw RGB24 to stdout)\n"
		"       moviehd encode <movie> <out.mkv> <width> <height> [quality 1..31]   (raw RGB24 from stdin)\n");
	return 2;
}
