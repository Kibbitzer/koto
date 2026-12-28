#include "src/engine/engine_priv.h"

#include "src/engine/pcm.h"
#include "src/engine/resample.h"

#include <stdint.h>
#include <stdlib.h>

/* The engine at a speed other than 1 (struct engine: engine_priv.h): the
 * point heard, and the DSP's output written.
 *
 * Speed. At any speed but 1 (`speed`, the loaded track's, x100) the DSP's
 * speed stage (sonic) does not make exactly input / speed output frames: its
 * output length drifts (-0.6% at 3x at 8 kHz), so a position is never
 * output x speed. `pos` stays the next source frame fed to the DSP (always
 * dec_pos once a chunk is in), and the input behind the output made so far
 * ends at pos - dsp_pending. Only what is still to be heard after that (the
 * output's queue, the resampler's held tail, output not yet written) is
 * converted back at the nominal speed, so the error is bounded by that
 * suffix and sonic's pitch period however long a book plays. `src0` is where
 * this run of output began (a restart's point, or 0 after a gapless switch):
 * the point heard is never before it. `wpos` counts output frames written
 * since then (from minus the previous track's resampler tail after a gapless
 * switch, as at speed 1), so past[] can find a point heard in an earlier
 * track. Restarts (a pause, seek or restore) begin at a source
 * frame with an empty speed stage and resampler: no lead-in, `phase` and
 * `skip` stay 0. A pass reads SPEED_PASS_FRAMES x speed source frames, so it
 * writes about SPEED_PASS_FRAMES output frames at any speed; that block is
 * written whole, across short writes (`unwritten` counts what is still to
 * go), and never decoded again. At a track's end the stage is flushed and
 * written before the next loads, which starts with an empty stage (the EQ
 * carries on when gapless). A track below the stage's 8000 Hz plays at 1x.
 *
 * A change of speed while playing drops nothing (speed_turn). What has been
 * written stays queued. The input the stage holds (under two pitch periods) is
 * written after it as it is, at 1x, and what follows is made at the new speed
 * from the next source frame, `pos`, by a stage that starts empty: its first
 * output is its first input, so there is no seam at either join, and no input
 * is stretched by a mix of two speeds. The resampler runs on through both. So
 * the output's queue can hold runs at several speeds: each that ended is a
 * past[] of this same load, with its own speed, and `src0` (at 1x `seg_at`) is
 * where the run being written began. */

/* At a speed other than 1: the source frame heard when `queued` output
 * frames of this track are still to be heard after what has been written.
 * The input behind the output made so far ends at pos - dsp_pending; what
 * follows the point heard (queued, the resampler's held tail and the block
 * not yet written) is taken back from there at the nominal speed, never to
 * before src0 (see the top of the file). */
static uint64_t speed_point(const engine_t *e, uint64_t queued) {
	if (!e->seg_live) return e->pos;
	uint64_t held = (uint64_t)dsp_pending(e->dsp); /* all fed since src0 */
	uint64_t end = e->pos > held ? e->pos - held : 0;
	uint64_t after = queued + (uint64_t)held_units(e) + (uint64_t)e->unwritten;
	uint64_t back = after * e->speed / (100 * (uint64_t)e->factor);
	return end > e->src0 + back ? end - back : e->src0;
}

/* The same for a run that ended (past[]), with rem of its output frames
 * still to be heard; in output frames of its track (source frames x factor). */
static uint64_t past_point(const engine_t *e, const past_t *p, uint64_t rem) {
	if (p->speed == 100) return p->frames - rem;
	uint64_t back = rem * p->speed / (100 * (uint64_t)e->factor);
	return (p->src_end > p->src0 + back ? p->src_end - back : p->src0) * (uint64_t)e->factor;
}

/* Output frames written of the run being written (negative while an earlier
 * run's tail is still in the resampler). */
static int64_t run_written(const engine_t *e) {
	return e->wpos - (e->speed == 100 ? (int64_t)e->seg_at : 0);
}

static int64_t out_queued(engine_t *e) {
	long d = e->out_open ? e->out->ops->delay(e->out) : 0;
	return d > 0 ? d : 0;
}

/* The point heard has reached the run being written. */
bool run_heard(engine_t *e) {
	return out_queued(e) <= run_written(e);
}

/* Where the output heard is, while PLAYING: in the loaded track (NULL) or in
 * the track returned, which ended while its end is still queued (just after a
 * gapless switch), with *units the point in it in output frames (source
 * frames x factor, plus `phase`) and *speed the speed it is heard at. A run of
 * the loaded track that ended (speed_turn) is the loaded track. Beyond the
 * history: the start of the oldest run in it, or of the one being written. */
const past_t *locate_heard(engine_t *e, uint64_t *units, uint16_t *speed) {
	int64_t queued = out_queued(e), written = run_written(e);
	*speed = e->speed;
	if (queued <= written) {
		*units = e->speed == 100 ? (uint64_t)(e->wpos - queued)
								 : speed_point(e, (uint64_t)queued) * (uint64_t)e->factor;
		return NULL;
	}
	*units = e->speed == 100 ? e->seg_at : e->src0 * (uint64_t)e->factor;
	uint64_t rem = (uint64_t)(queued - written); /* output frames of earlier runs still queued */
	const past_t *in = NULL;
	for (int i = e->npast - 1; i >= 0; i--) {
		in = &e->past[i];
		*speed = in->speed;
		uint64_t n = in->frames - in->start;
		if (rem <= n) {
			*units = past_point(e, in, rem);
			break;
		}
		rem -= n;
		*units = in->speed == 100 ? in->start : in->src0 * (uint64_t)e->factor;
	}
	return in && in->load != e->load ? in : NULL;
}

/* Frames of the current track heard so far: written minus still queued (at
 * speed, see speed_point). Right after a gapless switch the queue still holds
 * the previous track's tail: then it is the start of this one. */
uint64_t played_frames(engine_t *e) {
	if (e->out_open && e->state == ENGINE_PLAYING) {
		uint64_t units;
		uint16_t speed;
		if (locate_heard(e, &units, &speed)) return 0;
		return units / (uint64_t)e->factor;
	}
	return e->pos;
}

/* The speed (x100) of what is heard: the loaded track's, or while an earlier
 * run is still queued, that one's. */
uint16_t speed_heard(engine_t *e) {
	uint16_t speed = e->speed;
	uint64_t units;
	if (e->out_open && e->state == ENGINE_PLAYING) locate_heard(e, &units, &speed);
	return speed;
}

/* Ensures e->dspbuf can hold a full chunk's output at any speed at the track's
 * rate, so that only the first at speed allocates, not a change of it. */
static bool ensure_dspbuf(engine_t *e) {
	long need = dsp_max_out_slowest(e->dsp, CHUNK_FRAMES);
	if (need <= 0) return false;
	if (need <= e->dspcap && e->dspbuf) return true;
	int32_t *b = realloc(e->dspbuf, (size_t)need * 2 * sizeof *b);
	if (!b) return false;
	e->dspbuf = b;
	e->dspcap = need;
	return true;
}

/* At speed: n frames of the DSP's output, through the resampler when
 * upsampling (in CHUNK_FRAMES slices so rsbuf stays bounded to CHUNK_FRAMES * factor),
 * with ambient mixed in, dithered and written whole (a short
 * write is carried on from where it stopped; `unwritten` is what is still to go,
 * so that a failure still knows the point heard). Returns false if the write failed. */
static bool write_speed(engine_t *e, int32_t *p, long n) {
	if (e->factor > 1) {
		long rem_in = n;
		while (rem_in > 0) {
			long k = rem_in > CHUNK_FRAMES ? CHUNK_FRAMES : rem_in;
			long m = resampler_process(e->rs, p, k, e->rsbuf, CHUNK_FRAMES * e->factor);
			if (m < 0) return false;
			p += k * 2;
			rem_in -= k;
			amb_mix_out(e, e->rsbuf, m);
			pcm_quantize(e->rsbuf, m * 2, e->out_bits, &e->rng);
			int32_t *q = e->rsbuf;
			long left = m;
			while (left > 0) {
				e->unwritten = left + rem_in * e->factor;
				long w = out_write(e, q, left);
				if (w <= 0) return false;
				if (w > left) w = left;
				q += w * 2;
				left -= w;
				e->wpos += w;
			}
		}
		e->unwritten = 0;
		return true;
	}
	amb_mix_out(e, p, n);
	pcm_quantize(p, n * 2, e->out_bits, &e->rng);
	e->unwritten = n;
	while (e->unwritten > 0) {
		long w = out_write(e, p, e->unwritten);
		if (w <= 0) return false;
		if (w > e->unwritten) w = e->unwritten;
		p += w * 2;
		e->unwritten -= w;
		e->wpos += w;
	}
	return true;
}

/* At speed: what the stage still holds of the track, which ends here, is
 * written, so that the next starts from an empty stage. False if that failed
 * (the engine has stopped, or paused: write_failed). */
bool flush_speed(engine_t *e) {
	if (e->speed == 100 || !e->seg_live || !e->out_open) return true;
	long n = ensure_dspbuf(e) ? dsp_flush(e->dsp, e->dspbuf, e->dspcap) : -1;
	if (n < 0) {
		emit_error(e, e->index, "DSP failed", NULL);
		error_stop(e);
		return false;
	}
	if (!write_speed(e, e->dspbuf, n)) {
		write_failed(e);
		return false;
	}
	return true;
}

/* Before a change of speed: takes the input the stage holds into dspbuf, for
 * speed_turn to write. Its frames, or -1 if that failed (the engine has
 * stopped). */
long release_speed(engine_t *e) {
	if (e->speed == 100 || !e->seg_live || !e->out_open) return 0;
	long n = ensure_dspbuf(e) ? dsp_release(e->dsp, e->dspbuf, e->dspcap) : -1;
	if (n < 0) {
		emit_error(e, e->index, "DSP failed", NULL);
		error_stop(e);
	}
	return n;
}

/* A run of output at `speed` begins at source frame `at`, behind what the
 * resampler still holds of the one before. */
static void begin_run(engine_t *e, uint16_t speed, uint64_t at) {
	const int64_t held = held_units(e);
	e->speed = speed;
	e->phase = 0;
	e->unwritten = 0;
	e->src0 = at;
	e->seg_at = at * (uint64_t)e->factor;
	e->wpos = (speed == 100 ? (int64_t)e->seg_at : 0) - held;
	/* A resampler to be restarted (a seek just before) is by play_speed. */
	e->seg_live = speed != 100 && (e->factor == 1 || e->rs_live);
}

/* While PLAYING the speed has gone from `was` to e->speed (do_set_dsp, the DSP
 * configured): the run written so far joins past[], the n frames of input in
 * dspbuf (release_speed), the last before pos, are written as a run at 1x, and
 * the next begins at pos. False if that write failed (the engine has stopped,
 * or paused at the point heard: write_failed). */
bool speed_turn(engine_t *e, uint16_t was, long n) {
	/* Nothing written since a restart, or no output yet: the next pass starts
	 * a run at pos, whatever the speed. */
	if (!e->out_open || (was != 100 && !e->seg_live)) return true;
	const uint16_t now = e->speed;
	const uint64_t end = e->pos - (uint64_t)n;
	push_past(e, was, end);
	if (n > 0) {
		begin_run(e, 100, end);
		if (!write_speed(e, e->dspbuf, n)) {
			const unsigned load = e->load;
			write_failed(e);
			if (e->load == load) e->speed = now; /* else the reload's own */
			return false;
		}
		if (now == 100) return true;
		push_past(e, 100, e->pos);
	}
	begin_run(e, now, e->pos);
	return true;
}

/* At speed: a decoded chunk (stereo) through the DSP and out, starting a new
 * run of output at pos if none is live. Returns false if the DSP or the write
 * failed (the engine has stopped, or paused: write_failed). */
bool play_speed(engine_t *e, const int32_t *p, long got) {
	if (!e->seg_live) {
		e->src0 = e->pos;
		e->wpos = 0;
		e->phase = 0;
		e->unwritten = 0;
		if (e->factor > 1) {
			resampler_reset(e->rs);
			e->rs_live = true;
			e->skip = 0;
		}
		e->seg_live = true;
	}
	long n = ensure_dspbuf(e) ? dsp_process(e->dsp, p, got, e->dspbuf, e->dspcap) : -1;
	if (n < 0) {
		emit_error(e, e->index, "DSP failed", NULL);
		error_stop(e);
		return false;
	}
	e->pos = e->dec_pos;
	if (!write_speed(e, e->dspbuf, n)) {
		write_failed(e);
		return false;
	}
	return true;
}

/* The speed the loaded track plays at with settings s: 1 below the 8000 Hz
 * the speed stage needs. */
uint16_t track_speed(const engine_t *e, const dsp_settings_t *s) {
	return e->afmt.rate < 8000 ? 100 : s->speed_x100;
}
