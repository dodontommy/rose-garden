// license:BSD-3-Clause
// copyright-holders:Olivier Galibert, R. Belmont, MetalliC
// Adapted from MAME 0.289 src/devices/sound/ymz770.cpp (see ymz770.h): the YMZ770 parts of device_reset,
// sound_stream_update, sequencer, write and internal_reg_write as they are, with MAME's sound stream replaced by a
// count of the samples made, and the speaker's conversion of the right output (sound.cpp) added.
/*******************************************************************************

    Yamaha YMZ770B "AMMSL", YMZ770C "AMMS-A" and YMZ774 "AMMS2C"

    Emulation by R. Belmont and MetalliC
    AMM decode by Olivier Galibert

*******************************************************************************/
#include "ymz770.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace ibara {

// device_start: one decoder per channel over the whole ROM region, AMM format, most significant bit first, no
// position alignment. device_reset follows at power-on.
Ymz770::Ymz770(const std::vector<uint8_t> &rom) : m_rom(rom) {
  // Not in MAME: each channel's output buffer and the sequences, padding included, start at zero rather than as the
  // allocation left them, so that a save state (machine_state.cpp), which holds them whole, holds no uninitialised
  // bytes. Before, the buffer's bytes past what the decoder had written differed between two runs; the sound did not.
  std::memset(static_cast<void *>(m_sequences), 0, sizeof(m_sequences));
  for (auto &channel : m_channels) {
    std::memset(channel.output_data, 0, sizeof(channel.output_data));
    channel.is_playing = false;
    channel.decoder = std::make_unique<mpeg_audio>(m_rom.data(), mpeg_audio::AMM, false, 0);
  }
  for (auto &sequence : m_sequences) sequence.is_playing = false;
  reset();
}

Ymz770::~Ymz770() = default;

void Ymz770::reset() {
  for (auto &channel : m_channels) {
    channel.latch.pan = 64;
    channel.latch.pan_delay = 0;
    channel.latch.pan1 = 64;
    channel.latch.pan1_delay = 0;
    channel.latch.volume_target = 0;
    channel.latch.volume_delay = 0;
    channel.latch.volume2 = 0;

    channel.apply_params();

    channel.phrase = 0;
    channel.volume = 0;
    channel.loop = 0;

    channel.pending = false;
    channel.is_playing = false;
    channel.is_paused = false;
    channel.last_block = false;
    channel.output_remaining = 0;
    channel.output_ptr = 0;
    channel.atbl = 0;
    channel.pptr = 0;
    channel.decoder->clear();
  }
  for (auto &sequence : m_sequences) {
    sequence.delay = 0;
    sequence.sequence = 0;
    sequence.timer = 0;
    sequence.stopchan = 0;
    sequence.loop = 0;
    sequence.offset = 0;
    sequence.bank = 0;
    sequence.is_playing = false;
    sequence.is_paused = false;
  }
}

// sound_stream::update: the samples from the stream's write position up to and including `sample`.
void Ymz770::update_through(uint64_t sample) {
  if (sample < next_sample_) return;
  sound_stream_update(sample - next_sample_ + 1);
}

// The mono speaker takes output 1 (right) with gain 1.0. put_int stores double(sample) / 32768 as the stream's float
// sample; the speaker's stream adds it times the route's gain (all gains 1.0) to a zeroed float; output_push records
// std::clamp(int(sample * 32768), -32768, 32767).
void Ymz770::speaker_out(int32_t right) {
  if (!recording_) return;
  const auto stream_sample = static_cast<float>(static_cast<double>(right) / 32768);
  float input = 0.0f;
  input += stream_sample * 1.0f;
  speaker_.push_back(static_cast<int16_t>(std::clamp(static_cast<int>(input * 32768), -32768, 32767)));
}

void Ymz770::sound_stream_update(uint64_t samples) {
  for (uint64_t i = 0; i < samples; i++) {
    sequencer();

    // process channels
    int32_t mixl = 0;
    int32_t mixr = 0;

    for (auto &channel : m_channels) {
      if (channel.output_remaining == 0 && channel.is_playing && !channel.is_paused) {
      retry:
        if (channel.last_block) {
          if (channel.loop) {
            if (channel.loop != 255) --channel.loop;
            // loop sample
            channel.pending = true;
          } else {
            channel.is_playing = false;
            channel.output_remaining = 0;
            channel.decoder->clear();
          }
        }

        if (channel.is_playing) {
          // new phrase
          if (channel.pending) {
            int phrase = channel.phrase;
            channel.atbl = m_rom[4 * phrase] >> 4 & 7;
            channel.pptr = 8 * get_phrase_offs(phrase);

            // phrase transition is seamless most of the time, but AMM buffer 'contamination' should not be noticeable
            if (!channel.last_block && channel.latch.volume2 != channel.current.volume2) channel.decoder->clear();

            channel.pending = false;
          }

          // next block
          int sample_rate = m_sclock, channel_count;
          if (!channel.decoder->decode_buffer(channel.pptr, static_cast<int>(m_rom.size() * 8), channel.output_data,
                                              channel.output_remaining, sample_rate, channel_count, channel.atbl) ||
              channel.output_remaining == 0) {
            channel.is_playing = !channel.last_block;  // detect infinite retry loop
            channel.last_block = true;
            channel.output_remaining = 0;
            goto retry;
          }

          // it's not clear how exactly clock divider selection works, so far we simply set sample rate as per AMM
          // header, in theory may cause problems if samples will have it wrong or use several rates.
          if (sample_rate != static_cast<int>(m_sclock)) {
            // MAME then changes the stream's rate through a scheduler synchronize, which resamples the chip's output
            // for the speaker and stops the CPU's timeslice. Not modelled: reported once. No phrase of Ibara's ROM has
            // a block at another rate than 16,000 Hz (docs/notes/findings.md, "The sound chip").
            if (!reported_rate_) {
              reported_rate_ = true;
              std::fprintf(stderr, "ibara-headless: a sound phrase at %d Hz (a stream rate change) is not modelled\n",
                           sample_rate);
            }
            m_sclock = static_cast<uint32_t>(sample_rate);
          }

          channel.last_block = channel.output_remaining < 1152;
          channel.output_ptr = 0;
          channel.apply_params();
        }
      }

      if (channel.output_remaining > 0) {
        // force finish current block
        int32_t smpl = channel.output_data[channel.output_ptr++];

        // volume is linear, 0 - 128 (100%)
        smpl = (smpl * (channel.volume >> 17)) >> 7;
        smpl = (smpl * channel.current.volume2) >> 7;

        // pan seems linear, 0 - 128, where 0 = 100% left, 128 = 100% right, 64 = 50% left 50% right
        mixr += (smpl * channel.current.pan) >> 7;
        mixl += (smpl * (128 - channel.current.pan)) >> 7;

        channel.output_remaining--;
        if (channel.output_remaining == 0 && !channel.is_playing) channel.decoder->clear();
      }
    }

    if (m_mute)
      mixr = mixl = 0;
    else {
      // main volume is linear, 0 - 255, where 128 = 100%
      mixr *= m_vlma;
      mixl *= m_vlma;
      mixr >>= 7 - m_bsl;
      mixl >>= 7 - m_bsl;

      // Clip limiter: 0 - off, 1 - 6.02 dB (100%), 2 - 4.86 dB (87.5%), 3 - 3.52 dB (75%)
      constexpr int32_t ClipMax3 = 32768 * 75 / 100;
      constexpr int32_t ClipMax2 = 32768 * 875 / 1000;
      switch (m_cpl) {
        case 3:
          mixl = std::clamp(mixl, -ClipMax3, ClipMax3);
          mixr = std::clamp(mixr, -ClipMax3, ClipMax3);
          break;
        case 2:
          mixl = std::clamp(mixl, -ClipMax2, ClipMax2);
          mixr = std::clamp(mixr, -ClipMax2, ClipMax2);
          break;
        case 1:
          mixl = std::clamp(mixl, -32768, 32767);
          mixr = std::clamp(mixr, -32768, 32767);
          break;
      }
    }

    // stream.put_int(0, i, mixl, 32768) goes nowhere: cv1k.cpp routes only output 1 to the speaker.
    speaker_out(mixr);
    ++next_sample_;
  }
}

void Ymz770::sequencer() {
  for (auto &sequence : m_sequences) {
    if (sequence.is_playing) {
      if (sequence.delay > 0)
        sequence.delay--;
      else {
        int reg = get_rom_byte(sequence.offset++);
        uint8_t data = get_rom_byte(sequence.offset++);
        switch (reg) {
          case 0x0f:
            for (int ch = 0; ch < 8; ch++)  // might be wrong, ie not needed in case of loop
              if (sequence.stopchan & (1 << ch)) m_channels[ch].is_playing = false;
            if (sequence.loop)
              sequence.offset = get_seq_offs(sequence.sequence);  // loop sequence
            else
              sequence.is_playing = false;
            break;
          case 0x0e:
            sequence.delay = sequence.timer * 32 + 32 - 1;
            break;
          default:
            internal_reg_write(static_cast<uint8_t>(reg), data);
            break;
        }
      }
    }
  }
}

void Ymz770::write(uint32_t offset, uint8_t data, uint64_t sample) {
  if (offset & 1) {
    update_through(sample);
    internal_reg_write(m_cur_reg, data);
  } else
    m_cur_reg = data;
}

// The registers MAME leaves unimplemented only log there; they do nothing here.
void Ymz770::internal_reg_write(uint8_t reg, uint8_t data) {
  // global registers
  if (reg < 0x40) {
    switch (reg) {
      case 0x00:
        m_mute = data & 1;
        m_doen = data >> 1 & 1;
        break;

      case 0x01:
        m_vlma = data;
        break;

      case 0x02:
        m_bsl = data & 7;
        m_cpl = data >> 4 & 7;
        break;

      // unused
      default:
        break;
    }
  }

  // playback registers
  else if (reg < 0x60) {
    int ch = reg >> 2 & 0x07;

    switch (reg & 0x03) {
      case 0:
        m_channels[ch].phrase = data;
        break;

      case 1:
        m_channels[ch].volume = 128 << 17;
        m_channels[ch].latch.volume2 = data;
        break;

      case 2:
        m_channels[ch].latch.pan = static_cast<uint8_t>(data << 3);
        break;

      case 3:
        // both KON bits is 1 = "Keep Playing", do not restart channel in this case
        if ((data & 6) == 2 || ((data & 6) == 6 && !m_channels[ch].is_playing)) {
          m_channels[ch].pending = true;
          m_channels[ch].is_playing = true;
          m_channels[ch].last_block = false;
        } else if ((data & 6) == 0)
          m_channels[ch].is_playing = false;

        m_channels[ch].loop = (data & 1) ? 255 : 0;
        break;
    }
  }

  // sequencer registers
  else if (reg >= 0x80) {
    int ch = reg >> 4 & 0x07;

    switch (reg & 0x0f) {
      case 0:  // SQSN
        m_sequences[ch].sequence = data;
        break;
      case 1:  // SQON SQLP
        // both KON bits 1 is "Keep Playing"
        if ((data & 6) == 2 || ((data & 6) == 6 && !m_sequences[ch].is_playing)) {
          m_sequences[ch].offset = get_seq_offs(m_sequences[ch].sequence);
          m_sequences[ch].delay = 0;
          m_sequences[ch].is_playing = true;
        } else if ((data & 6) == 0 && m_sequences[ch].is_playing) {
          m_sequences[ch].is_playing = false;
          for (int i = 0; i < 8; i++)
            if (m_sequences[ch].stopchan & (1 << i)) m_channels[i].is_playing = false;
        }

        m_sequences[ch].loop = data & 1;
        break;
      case 2:  // TMRH
        m_sequences[ch].timer = static_cast<uint16_t>((m_sequences[ch].timer & 0x00ff) | (data << 8));
        break;
      case 3:  // TMRL
        m_sequences[ch].timer = static_cast<uint16_t>((m_sequences[ch].timer & 0xff00) | data);
        break;
      case 6:  // SQOF
        m_sequences[ch].stopchan = data;
        break;
      // case 4: // TGST "ON trigger playback channel selection bitmask"
      // case 5: // TGEN "OFF trigger playback channel selection bitmask"
      // case 7: // YMZ770: unused, but CV1K games write 1 here
      // case 8: // YMZ770: docs said "set to 01h" but CV1K games never write it
      default:
        break;
    }
  }
}

}  // namespace ibara
