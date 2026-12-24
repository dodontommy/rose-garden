// license:BSD-3-Clause
// copyright-holders:Olivier Galibert, R. Belmont, MetalliC
// The Yamaha YMZ770C "AMMS-A", the CV1000's sound chip, as MAME 0.289 models it. Adapted from MAME's
// src/devices/sound/ymz770.cpp and ymz770.h (the YMZ770 only, not the YMZ774), and from the way
// src/mame/cave/cv1k.cpp wires it: 16.384 MHz with a divider of 1024, so one sample every 6,400 CPU cycles exactly
// (16,000 Hz), write-only at 0x10400000-0x10400007, its 8 MB ROM region u23 + u24, and only its right output routed
// to the mono speaker with gain 1.0.
//
// MAME's sound stream makes the chip's samples lazily: a data write first brings the stream up to date
// (sound_stream::update), which produces every sample up to and including the one the write's time falls in, and
// only then changes the registers. The periodic stream updates in between only produce samples the same way, so the
// samples depend only on each write's time; the runner produces them at the writes and at the end of the run.
#pragma once
#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

#include "mpeg_audio.h"

namespace ibara {

class Ymz770 {
 public:
  // The chip's samples per second at its clock (m_sclock = clock() / m_divider).
  static constexpr uint32_t kSampleRate = 16'384'000 / 1024;

  // `rom` is the "ymz770" region (u23 then u24, 8 MB); it must outlive the chip.
  explicit Ymz770(const std::vector<uint8_t> &rom);
  ~Ymz770();
  Ymz770(const Ymz770 &) = delete;
  Ymz770 &operator=(const Ymz770 &) = delete;

  // device_reset.
  void reset();

  // ymz770_device::write: an even offset selects a register, an odd one writes it. `sample` is the index of the
  // stream sample the write's time falls in (sound_stream::get_current_sample_index); the stream is brought up to
  // date through it before an odd write.
  void write(uint32_t offset, uint8_t data, uint64_t sample);

  // Produces every sample up to and including `sample` that is not produced yet.
  void update_through(uint64_t sample);

  // Whether the speaker's samples are kept (speaker()). Off, they are made and dropped.
  void set_recording(bool on) { recording_ = on; }
  // What the mono speaker got from power-on, one 16-bit sample each as MAME's sound manager puts it in its
  // recording (sound_manager::output_push).
  const std::vector<int16_t> &speaker() const { return speaker_; }
  // Appends the speaker's kept samples to `out` and forgets them, so a program that plays the sound as it is made
  // does not keep it all. The samples still made are not affected.
  void take_speaker(std::vector<int16_t> &out) {
    out.insert(out.end(), speaker_.begin(), speaker_.end());
    speaker_.clear();
  }
  // Samples produced so far.
  uint64_t samples_done() const { return next_sample_; }
  // Forgets the last `n` samples kept (at most all of them): those of frames a quick state goes back over
  // (Machine::quick_load).
  void drop_speaker(uint64_t n) {
    speaker_.resize(speaker_.size() - static_cast<size_t>(std::min<uint64_t>(n, speaker_.size())));
  }

  // Save states (state.h, machine_state.cpp): the registers, channels, sequences and decoders, and the stream's
  // position. The speaker's kept samples are output, not state: a load leaves them as they are.
  void save(StateWriter &w) const;
  void load(StateReader &r);

 private:
  struct ymz_voice_params {
    uint8_t pan;
    uint8_t pan_delay;
    uint8_t pan1;
    uint8_t pan1_delay;
    uint8_t volume_target;
    uint8_t volume_delay;
    uint8_t volume2;
  };

  struct ymz_channel {
    ymz_voice_params current;
    ymz_voice_params latch;
    void apply_params() { current = latch; }

    uint16_t phrase;
    int32_t volume;
    uint8_t loop;

    bool pending;
    bool is_playing;
    bool is_paused;
    bool last_block;

    std::unique_ptr<mpeg_audio> decoder;

    int16_t output_data[0x1000];
    int output_remaining;
    int output_ptr;
    int atbl;
    int pptr;
  };

  struct ymz_sequence {
    uint32_t delay;
    uint16_t sequence;
    uint16_t timer;
    uint16_t stopchan;
    uint8_t loop;
    uint32_t offset;
    uint8_t bank;
    bool is_playing;
    bool is_paused;
  };

  void sound_stream_update(uint64_t samples);
  void sequencer();
  void internal_reg_write(uint8_t reg, uint8_t data);
  uint32_t get_phrase_offs(int phrase) const {
    return m_rom[(4 * phrase) + 1] << 16 | m_rom[(4 * phrase) + 2] << 8 | m_rom[(4 * phrase) + 3];
  }
  uint32_t get_seq_offs(int sqn) const {
    return m_rom[(4 * sqn) + 1 + 0x400] << 16 | m_rom[(4 * sqn) + 2 + 0x400] << 8 | m_rom[(4 * sqn) + 3 + 0x400];
  }
  uint8_t get_rom_byte(uint32_t offset) const { return m_rom[offset % m_rom.size()]; }
  void speaker_out(int32_t right);

  const std::vector<uint8_t> &m_rom;
  uint32_t m_sclock = kSampleRate;

  uint8_t m_cur_reg = 0;
  uint8_t m_mute = 0;   // mute chip
  uint8_t m_doen = 0;   // digital output enable
  uint8_t m_vlma = 0;   // overall volume L0/R0
  uint8_t m_vlma1 = 0;  // overall volume L1/R1
  uint8_t m_bsl = 0;    // boost level
  uint8_t m_cpl = 0;    // clip limiter

  ymz_channel m_channels[16];
  ymz_sequence m_sequences[8];

  uint64_t next_sample_ = 0;  // the stream's write position: the index of the next sample to produce
  bool recording_ = false;
  bool reported_rate_ = false;
  std::vector<int16_t> speaker_;
};

}  // namespace ibara
