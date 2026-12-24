// Save states: each part of the machine writes and reads back every field that decides what it does next
// (machine.h, Machine::save_state). Nothing here runs while the machine emulates, so it changes nothing the machine
// computes. Fields that only report (the first unmodelled accesses, a CPU trace) are not state.
#include <algorithm>
#include <cstring>

#include "crc32.h"
#include "cv1k_blitter.h"
#include "cv1k_bus.h"
#include "machine.h"
#include "mpeg_audio.h"
#include "nand_flash.h"
#include "rtc9701.h"
#include "sh3.h"
#include "sh7709s_onchip.h"
#include "state.h"
#include "ymz770.h"

namespace ibara {
namespace {

// Changes whenever a part writes other fields or in another order.
constexpr char kMagic[8] = {'I', 'B', 'S', 'T', 'A', 'T', 'E', '\0'};
constexpr uint32_t kVersion = 2;

void put_when(StateWriter &w, const std::optional<When> &t) {
  w.pod(t.has_value());
  w.pod(t.value_or(When{}));
}

void get_when(StateReader &r, std::optional<When> &t) {
  const bool set = r.get<bool>();
  const When v = r.get<When>();
  if (set)
    t = v;
  else
    t.reset();
}

}  // namespace

void Sh3::save(StateWriter &w) const {
  w.pod(s_);
  w.pod(icount_);
  w.pod(cycles_);
  w.pod(running_);
  w.pod(aborted_);
  w.pod(slice_start_);
  w.pod(slice_budget_);
  w.pod(slice_stolen_);
  put_when(w, spin_end_);
  w.pod(tra_);
  w.pod(expevt_);
  w.pod(intevt_);
  w.pod(intevt2_);
  w.pod(exception_priority_);
  w.pod(exception_requesting_);
  w.pod(pending_irq_);
  w.pod(test_irq_);
  w.pod(irq_line_state_);
  w.pod(irq_line_held_);
  // Cache timing's state (whether the timing is on is a setting of the run, not state).
  cache_.save(w);
  w.pod(pending_);
  w.pod(drc_pc_);
  w.pod(arg0_);
  w.pod(slot_update_);
  if (!w.quick) code_.save(w);
}

void Sh3::save_code(StateWriter &w) const { code_.save(w); }

bool Sh3::code_back() {
  const bool cut = code_.back();
  desc_info_.resize(std::min(desc_info_.size(), code_.size()));
  sync_desc_info();
  return cut;
}

void Sh3::load_code(StateReader &r) {
  code_.load(r);
  desc_info_.clear();
  sync_desc_info();
}

void Sh3::load(StateReader &r) {
  r.pod(s_);
  r.pod(icount_);
  r.pod(cycles_);
  r.pod(running_);
  r.pod(aborted_);
  r.pod(slice_start_);
  r.pod(slice_budget_);
  r.pod(slice_stolen_);
  get_when(r, spin_end_);
  r.pod(tra_);
  r.pod(expevt_);
  r.pod(intevt_);
  r.pod(intevt2_);
  r.pod(exception_priority_);
  r.pod(exception_requesting_);
  r.pod(pending_irq_);
  r.pod(test_irq_);
  r.pod(irq_line_state_);
  r.pod(irq_line_held_);
  cache_.load(r);
  r.pod(pending_);
  r.pod(drc_pc_);
  r.pod(arg0_);
  r.pod(slot_update_);
  if (!r.quick) load_code(r);
}

void Sh7709sOnChip::save(StateWriter &w) const {
  w.pod(values_);
  w.pod(wtcnt_);
  w.pod(wtcsr_);
  w.pod(ipra_);
  w.pod(iprc_);
  w.pod(irr0_);
  w.pod(tmu_);
  w.pod(dmac_);
  w.pod(timer_set_);
  w.pod(timer_expire_);
  w.pod(missed_);
}

void Sh7709sOnChip::load(StateReader &r) {
  r.pod(values_);
  r.pod(wtcnt_);
  r.pod(wtcsr_);
  r.pod(ipra_);
  r.pod(iprc_);
  r.pod(irr0_);
  r.pod(tmu_);
  r.pod(dmac_);
  r.pod(timer_set_);
  r.pod(timer_expire_);
  r.pod(missed_);
}

void Rtc9701::save(StateWriter &w) const {
  w.pod(latch_);
  w.pod(reset_line_);
  w.pod(state_);
  w.pod(cmd_stream_pos_);
  w.pod(current_cmd_);
  w.pod(address_pos_);
  w.pod(current_address_);
  w.pod(current_data_);
  w.pod(data_pos_);
  w.pod(data_);
  w.pod(rtc_);
}

void Rtc9701::load(StateReader &r) {
  r.pod(latch_);
  r.pod(reset_line_);
  r.pod(state_);
  r.pod(cmd_stream_pos_);
  r.pod(current_cmd_);
  r.pod(address_pos_);
  r.pod(current_address_);
  r.pod(current_data_);
  r.pod(data_pos_);
  r.pod(data_);
  r.pod(rtc_);
}

void Cv1kBlitter::save(StateWriter &w) const {
  if (!w.quick) w.rle(vram_);
  w.pod(clip_);
  w.pod(gfx_addr_);
  w.pod(gfx_scroll_x_);
  w.pod(gfx_scroll_y_);
  w.pod(gfx_clip_x_);
  w.pod(gfx_clip_y_);
  w.pod(gfx_clip_x_shadow_);
  w.pod(gfx_clip_y_shadow_);
  w.pod(busy_);
  w.pod(blit_delay_ns_);
  w.pod(blit_idle_op_bytes_);
  put_when(w, busy_until_);
  if (w.quick)
    w.vec(firmware_);
  else
    w.rle(firmware_);
  w.pod(firmware_pos_);
  w.pod(firmware_port_);
  w.pod(firmware_version_);
}

void Cv1kBlitter::load(StateReader &r) {
  if (!r.quick) {
    r.rle(vram_);
    std::fill(vram_written_.begin(), vram_written_.end(), uint8_t{1});
  }
  r.pod(clip_);
  r.pod(gfx_addr_);
  r.pod(gfx_scroll_x_);
  r.pod(gfx_scroll_y_);
  r.pod(gfx_clip_x_);
  r.pod(gfx_clip_y_);
  r.pod(gfx_clip_x_shadow_);
  r.pod(gfx_clip_y_shadow_);
  r.pod(busy_);
  r.pod(blit_delay_ns_);
  r.pod(blit_idle_op_bytes_);
  get_when(r, busy_until_);
  if (r.quick)
    r.vec(firmware_, firmware_.size());
  else
    r.rle(firmware_);
  r.pod(firmware_pos_);
  r.pod(firmware_port_);
  r.pod(firmware_version_);
}

void NandFlash::save(StateWriter &w) const {
  w.vec(pagereg_);
  w.pod(mode_);
  w.pod(pointer_mode_);
  w.pod(page_addr_);
  w.pod(byte_addr_);
  w.pod(addr_load_ptr_);
  w.pod(status_);
  w.pod(accumulated_status_);
  w.pod(mode_3065_);
  w.pod(program_byte_count_);
  // The pages changed since the ROM set was read, as they are now.
  w.pod(static_cast<uint32_t>(original_.size()));
  for (const auto &[page, bytes] : original_) {
    w.pod(page);
    w.bytes(data_.data() + size_t{page} * kPageTotalSize, kPageTotalSize);
  }
}

void NandFlash::load(StateReader &r) {
  r.vec(pagereg_, kPageTotalSize);
  r.pod(mode_);
  r.pod(pointer_mode_);
  r.pod(page_addr_);
  r.pod(byte_addr_);
  r.pod(addr_load_ptr_);
  r.pod(status_);
  r.pod(accumulated_status_);
  r.pod(mode_3065_);
  r.pod(program_byte_count_);
  const auto n = r.get<uint32_t>();
  if (n > kNumPages) throw StateError("the state is damaged");
  std::map<uint32_t, std::vector<uint8_t>> pages;
  for (uint32_t i = 0; i < n; ++i) {
    const auto page = r.get<uint32_t>();
    if (page >= kNumPages) throw StateError("the state is damaged");
    std::vector<uint8_t> bytes(kPageTotalSize);
    r.bytes(bytes.data(), bytes.size());
    pages[page] = std::move(bytes);
  }
  // Every page this chip has changed as the set had it, then the state's pages as they were.
  for (const auto &[page, bytes] : original_)
    std::copy(bytes.begin(), bytes.end(), data_.begin() + static_cast<std::ptrdiff_t>(size_t{page} * kPageTotalSize));
  for (const auto &[page, bytes] : pages) {
    keep_original(page);
    std::copy(bytes.begin(), bytes.end(), data_.begin() + static_cast<std::ptrdiff_t>(size_t{page} * kPageTotalSize));
  }
}

void mpeg_audio::save(StateWriter &w) const {
  w.pod(m_sampling_rate);
  w.pod(m_last_frame_number);
  w.pod(m_param_index);
  w.pod(m_cbr_param_index);
  w.pod(m_channel_count);
  w.pod(m_total_bands);
  w.pod(m_joint_bands);
  w.pod(m_band_param);
  w.pod(m_scfsi);
  w.pod(m_scf);
  w.pod(m_amp_values);
  w.pod(m_bdata);
  w.pod(m_subbuffer);
  w.pod(m_audio_buffer);
  w.pod(m_audio_buffer_pos);
  w.pod(m_current_pos);
  w.pod(m_current_limit);
}

void mpeg_audio::load(StateReader &r) {
  r.pod(m_sampling_rate);
  r.pod(m_last_frame_number);
  r.pod(m_param_index);
  r.pod(m_cbr_param_index);
  r.pod(m_channel_count);
  r.pod(m_total_bands);
  r.pod(m_joint_bands);
  r.pod(m_band_param);
  r.pod(m_scfsi);
  r.pod(m_scf);
  r.pod(m_amp_values);
  r.pod(m_bdata);
  r.pod(m_subbuffer);
  r.pod(m_audio_buffer);
  r.pod(m_audio_buffer_pos);
  r.pod(m_current_pos);
  r.pod(m_current_limit);
}

void Ymz770::save(StateWriter &w) const {
  w.pod(m_sclock);
  w.pod(m_cur_reg);
  w.pod(m_mute);
  w.pod(m_doen);
  w.pod(m_vlma);
  w.pod(m_vlma1);
  w.pod(m_bsl);
  w.pod(m_cpl);
  for (const ymz_channel &c : m_channels) {
    w.pod(c.current);
    w.pod(c.latch);
    w.pod(c.phrase);
    w.pod(c.volume);
    w.pod(c.loop);
    w.pod(c.pending);
    w.pod(c.is_playing);
    w.pod(c.is_paused);
    w.pod(c.last_block);
    w.pod(c.output_data);
    w.pod(c.output_remaining);
    w.pod(c.output_ptr);
    w.pod(c.atbl);
    w.pod(c.pptr);
    c.decoder->save(w);
  }
  w.pod(m_sequences);
  w.pod(next_sample_);
}

void Ymz770::load(StateReader &r) {
  r.pod(m_sclock);
  r.pod(m_cur_reg);
  r.pod(m_mute);
  r.pod(m_doen);
  r.pod(m_vlma);
  r.pod(m_vlma1);
  r.pod(m_bsl);
  r.pod(m_cpl);
  for (ymz_channel &c : m_channels) {
    r.pod(c.current);
    r.pod(c.latch);
    r.pod(c.phrase);
    r.pod(c.volume);
    r.pod(c.loop);
    r.pod(c.pending);
    r.pod(c.is_playing);
    r.pod(c.is_paused);
    r.pod(c.last_block);
    r.pod(c.output_data);
    r.pod(c.output_remaining);
    r.pod(c.output_ptr);
    r.pod(c.atbl);
    r.pod(c.pptr);
    c.decoder->load(r);
  }
  r.pod(m_sequences);
  r.pod(next_sample_);
}

void Cv1kBus::save(StateWriter &w) const {
  if (!w.quick) w.rle(cache_ram_);
  w.pod(eeprom_lines_);
  w.pod(port_c_);
  w.pod(port_d_);
  w.pod(port_l_);
  onchip_.save(w);
  rtc_.save(w);
  nand_.save(w);
  blitter_.save(w);
  sound_.save(w);
}

void Cv1kBus::load(StateReader &r) {
  if (!r.quick) {
    r.rle(cache_ram_);
    std::fill(cache_written_.begin(), cache_written_.end(), uint8_t{1});
  }
  r.pod(eeprom_lines_);
  r.pod(port_c_);
  r.pod(port_d_);
  r.pod(port_l_);
  onchip_.load(r);
  rtc_.load(r);
  nand_.load(r);
  blitter_.load(r);
  sound_.load(r);
}

std::vector<uint8_t> Machine::save_state() const {
  std::vector<uint8_t> out;
  out.reserve(size_t{64} << 20);
  StateWriter w(out);
  w.bytes(kMagic, sizeof kMagic);
  w.pod(kVersion);
  w.pod(program_crc());
  w.rle(work_ram_);
  w.rle(picture_);
  w.rle(drawn_);
  w.pod(buttons_);
  w.pod(frame_);
  w.pod(rtc_ticks_);
  cpu_->save(w);
  bus_->save(w);
  return out;
}

uint32_t Machine::program_crc() const {
  if (!program_crc_known_) {
    program_crc_ = crc32(0, roms_.program.data(), roms_.program.size());
    program_crc_known_ = true;
  }
  return program_crc_;
}

void Machine::load_state(const std::vector<uint8_t> &state) { load_state(state, true); }

void Machine::load_own_state(const std::vector<uint8_t> &state) { load_state(state, false); }

void Machine::load_state(const std::vector<uint8_t> &state, bool keep_before) {
  {
    StateReader head(state.data(), state.size());
    char magic[sizeof kMagic];
    head.bytes(magic, sizeof magic);
    if (std::memcmp(magic, kMagic, sizeof kMagic) != 0) throw StateError("not a save state");
    if (head.get<uint32_t>() != kVersion) throw StateError("the state is from another version of the program");
    if (head.get<uint32_t>() != program_crc()) throw StateError("the state is from another ROM set");
  }
  drop_quick_state();  // nothing goes back past a state loaded
  // A state damaged past its head is found only while it is read: the machine as it was is put back then.
  const std::vector<uint8_t> before = keep_before ? save_state() : std::vector<uint8_t>();
  auto read = [this](const std::vector<uint8_t> &s) {
    StateReader r(s.data(), s.size());
    char magic[sizeof kMagic];
    r.bytes(magic, sizeof magic);
    r.get<uint32_t>();
    r.get<uint32_t>();
    r.rle(work_ram_);
    r.rle(picture_);
    r.rle(drawn_);
    r.pod(buttons_);
    r.pod(frame_);
    r.pod(rtc_ticks_);
    cpu_->load(r);
    bus_->load(r);
    if (!r.at_end()) throw StateError("the state is damaged");
  };
  // Work RAM changes here behind the bus's back: every page is hashed again.
  std::vector<uint8_t> &written = bus_->ram_written();
  try {
    read(state);
  } catch (const StateError &) {
    if (keep_before) read(before);
    std::fill(written.begin(), written.end(), uint8_t{1});
    if (engine_) engine_->state_loaded();
    throw;
  }
  std::fill(written.begin(), written.end(), uint8_t{1});
  if (engine_) engine_->state_loaded();
}

namespace {

// Brings the chunks flagged in `written` (a flag per 1 << `shift` values) of `to` level with `from`, clearing the
// flags, and calls `copied(chunk)` for each. Returns the bytes copied.
template <typename T, typename F>
uint64_t level(const std::vector<T> &from, std::vector<T> &to, uint8_t *written, const uint8_t *also, int shift,
               F copied) {
  const size_t chunks = from.size() >> shift, chunk = size_t{1} << shift;
  uint64_t bytes = 0;
  for (size_t c = 0; c < chunks; ++c) {
    if (!written[c] && !(also && also[c])) continue;
    // Runs of flagged chunks in one copy.
    size_t e = c + 1;
    while (e < chunks && (written[e] || (also && also[e]))) ++e;
    std::memcpy(to.data() + (c << shift), from.data() + (c << shift), (e - c) * chunk * sizeof(T));
    bytes += (e - c) * chunk * sizeof(T);
    for (size_t i = c; i < e; ++i) {
      written[i] = 0;
      copied(i);
    }
    c = e - 1;
  }
  return bytes;
}

}  // namespace

Machine::Quick &Machine::quick() {
  if (quick_) return *quick_;
  quick_ = std::make_unique<Quick>();
  Quick &q = *quick_;
  // The first save copies everything.
  q.work_ram.assign(work_ram_.size(), 0);
  q.cache_ram.assign(bus_->cache_ram().size(), 0);
  q.vram.assign(bus_->blitter().vram().size(), 0);
  q.ram_unseen.assign(bus_->ram_written().size(), 1);
  std::fill(bus_->cache_written().begin(), bus_->cache_written().end(), uint8_t{1});
  std::fill(bus_->blitter().vram_written().begin(), bus_->blitter().vram_written().end(), uint8_t{1});
  return q;
}

void Machine::quick_save() {
  Quick &q = quick();
  q.fields.clear();
  StateWriter w(q.fields, true);
  w.pod(buttons_);
  w.pod(frame_);
  w.pod(rtc_ticks_);
  w.vec(picture_);
  w.vec(drawn_);
  cpu_->save(w);
  bus_->save(w);
  // The code model: kept as it is from here, its changes undone on the way back.
  cpu_->code_mark();
  q.code_changes = cpu_->code_changes();
  q.samples = bus_->sound().samples_done();
  // Work RAM's pages: a flag cleared here is one ram_crc has not seen yet.
  uint8_t *written = bus_->ram_written().data();
  for (size_t p = 0; p < crc_unseen_.size(); ++p) crc_unseen_[p] |= written[p];
  q.stats.saved_bytes += level(work_ram_, q.work_ram, written, q.ram_unseen.data(), Cv1kBus::kRamPageShift,
                               [&](size_t p) { q.ram_unseen[p] = 0; });
  q.stats.saved_bytes += level(bus_->cache_ram(), q.cache_ram, bus_->cache_written().data(), nullptr,
                               Cv1kBus::kRamPageShift, [](size_t) {});
  Cv1kBlitter &b = bus_->blitter();
  q.stats.saved_bytes += level(b.vram(), q.vram, b.vram_written().data(), nullptr, Cv1kBlitter::kWrittenShift,
                               [](size_t) {});
  q.saved = true;
  ++q.stats.saves;
}

void Machine::quick_load() {
  if (!quick_ || !quick_->saved) throw StateError("no quick state was saved");
  Quick &q = *quick_;
  // The samples kept from the frames gone back over.
  Ymz770 &chip = bus_->sound();
  chip.drop_speaker(chip.samples_done() - q.samples);
  uint8_t *written = bus_->ram_written().data();
  q.stats.loaded_bytes += level(q.work_ram, work_ram_, written, q.ram_unseen.data(), Cv1kBus::kRamPageShift,
                                [&](size_t p) {
                                  q.ram_unseen[p] = 0;
                                  crc_unseen_[p] = 1;  // changed behind the bus: hashed again
                                });
  q.stats.loaded_bytes += level(q.cache_ram, bus_->cache_ram(), bus_->cache_written().data(), nullptr,
                                Cv1kBus::kRamPageShift, [](size_t) {});
  Cv1kBlitter &b = bus_->blitter();
  q.stats.loaded_bytes += level(q.vram, b.vram_for_quick_state(), b.vram_written().data(), nullptr,
                                Cv1kBlitter::kWrittenShift, [](size_t) {});
  StateReader r(q.fields.data(), q.fields.size(), true);
  r.pod(buttons_);
  r.pod(frame_);
  r.pod(rtc_ticks_);
  r.vec(picture_, picture_.size());
  r.vec(drawn_, drawn_.size());
  cpu_->load(r);
  bus_->load(r);
  // The code model put back; the engine's blocks compared with RAM again before they run, those made from the code
  // model's entries cut off forgotten (all of them, if it was reset or loaded since).
  bool cut = true;
  if (cpu_->code_changes() != q.code_changes) {
    cut = cpu_->code_back();
    ++q.stats.code_loads;
  }
  cpu_->code_mark();
  q.code_changes = cpu_->code_changes();
  if (engine_) {
    if (cut)
      engine_->code_cut(cpu_->code_size());
    else
      engine_->state_loaded();
  }
  ++q.stats.loads;
}

void Machine::drop_quick_state() {
  quick_.reset();
  cpu_->code_unmark();
}

void Machine::note_unseen(size_t page) const {
  if (quick_ && bus_->ram_written()[page]) quick_->ram_unseen[page] = 1;
}

Machine::~Machine() = default;

Machine::QuickStats Machine::quick_stats() const { return quick_ ? quick_->stats : QuickStats{}; }

}  // namespace ibara
