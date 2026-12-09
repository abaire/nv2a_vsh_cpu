#include <boost/test/unit_test.hpp>
#include <cstring>

#include "nv2a_vsh_disassembler.h"
#include "nv2a_vsh_emulator.h"

static const float kZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};

static void clear_step(Nv2aVshStep* out) {
  out->is_final = false;
  memset(out->mac.outputs, 0, sizeof(out->mac.outputs));
  memset(out->mac.inputs, 0, sizeof(out->mac.inputs));
  memset(out->ilu.outputs, 0, sizeof(out->ilu.outputs));
  memset(out->ilu.inputs, 0, sizeof(out->ilu.inputs));

  out->mac.opcode = NV2AOP_NOP;
  out->mac.inputs[0].type = NV2ART_NONE;
  out->mac.inputs[0].swizzle[0] = NV2ASW_X;
  out->mac.inputs[0].swizzle[1] = NV2ASW_Y;
  out->mac.inputs[0].swizzle[2] = NV2ASW_Z;
  out->mac.inputs[0].swizzle[3] = NV2ASW_W;
  out->mac.inputs[1].type = NV2ART_NONE;
  out->mac.inputs[1].swizzle[0] = NV2ASW_X;
  out->mac.inputs[1].swizzle[1] = NV2ASW_Y;
  out->mac.inputs[1].swizzle[2] = NV2ASW_Z;
  out->mac.inputs[1].swizzle[3] = NV2ASW_W;
  out->mac.inputs[2].type = NV2ART_NONE;
  out->mac.inputs[2].swizzle[0] = NV2ASW_X;
  out->mac.inputs[2].swizzle[1] = NV2ASW_Y;
  out->mac.inputs[2].swizzle[2] = NV2ASW_Z;
  out->mac.inputs[2].swizzle[3] = NV2ASW_W;
  out->mac.outputs[0].type = NV2ART_NONE;
  out->mac.outputs[1].type = NV2ART_NONE;

  out->ilu.opcode = NV2AOP_NOP;
  out->ilu.inputs[0].type = NV2ART_NONE;
  out->ilu.inputs[0].swizzle[0] = NV2ASW_X;
  out->ilu.inputs[0].swizzle[1] = NV2ASW_Y;
  out->ilu.inputs[0].swizzle[2] = NV2ASW_Z;
  out->ilu.inputs[0].swizzle[3] = NV2ASW_W;
  out->ilu.inputs[1].type = NV2ART_NONE;
  out->ilu.inputs[1].swizzle[0] = NV2ASW_X;
  out->ilu.inputs[1].swizzle[1] = NV2ASW_Y;
  out->ilu.inputs[1].swizzle[2] = NV2ASW_Z;
  out->ilu.inputs[1].swizzle[3] = NV2ASW_W;
  out->ilu.inputs[2].type = NV2ART_NONE;
  out->ilu.inputs[2].swizzle[0] = NV2ASW_X;
  out->ilu.inputs[2].swizzle[1] = NV2ASW_Y;
  out->ilu.inputs[2].swizzle[2] = NV2ASW_Z;
  out->ilu.inputs[2].swizzle[3] = NV2ASW_W;
  out->ilu.outputs[0].type = NV2ART_NONE;
  out->ilu.outputs[1].type = NV2ART_NONE;
}

static void set_input(Nv2aVshInput* in, Nv2aVshRegisterType type,
                      uint32_t index) {
  in->type = type;
  in->index = index;
}

static void set_output(Nv2aVshOutput* out, Nv2aVshRegisterType type,
                       uint32_t index) {
  out->type = type;
  out->index = index;
  out->writemask = NV2AWM_XYZW;
}

static void set_register(float* bank, uint32_t index, float x, float y, float z,
                         float w) {
  float* reg = bank + index * 4;
  reg[0] = x;
  reg[1] = y;
  reg[2] = z;
  reg[3] = w;
}

static void expect_register(const float* bank, uint32_t index, float x, float y,
                            float z, float w) {
  BOOST_TEST_INFO("register " << index);
  BOOST_TEST(bank[index * 4 + 0] == x);
  BOOST_TEST(bank[index * 4 + 1] == y);
  BOOST_TEST(bank[index * 4 + 2] == z);
  BOOST_TEST(bank[index * 4 + 3] == w);
}

static void expect_zero_register(const float* bank, uint32_t index) {
  expect_register(bank, index, kZero[0], kZero[1], kZero[2], kZero[3]);
}

static void expect_bank_unchanged(const float* bank, const float* before,
                                  uint32_t register_count) {
  for (uint32_t i = 0; i < register_count; ++i) {
    for (uint32_t c = 0; c < 4; ++c) {
      BOOST_TEST_INFO("register " << i << " component " << c);
      BOOST_TEST(bank[i * 4 + c] == before[i * 4 + c]);
    }
  }
}

static void make_mov(Nv2aVshStep* step, Nv2aVshRegisterType input_type,
                     uint32_t input_index) {
  clear_step(step);
  step->mac.opcode = NV2AOP_MOV;
  set_input(&step->mac.inputs[0], input_type, input_index);
}

BOOST_AUTO_TEST_SUITE(register_bounds_suite)

BOOST_AUTO_TEST_CASE(read_past_input_bank_returns_zero) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  for (uint32_t i = 0; i < 16; ++i) {
    set_register(state.input_regs, i, (float)i, (float)i + 0.25f,
                 (float)i + 0.5f, (float)i + 0.75f);
  }

  Nv2aVshStep step;
  make_mov(&step, NV2ART_INPUT, 16);
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 0);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_zero_register(state.output_regs, 0);

  // The last valid input register still reads normally.
  make_mov(&step, NV2ART_INPUT, 15);
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 0);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_register(state.output_regs, 0, 15.0f, 15.25f, 15.5f, 15.75f);
}

BOOST_AUTO_TEST_CASE(read_past_temporary_bank_returns_zero) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  for (uint32_t i = 0; i < 12; ++i) {
    set_register(state.temp_regs, i, (float)i, (float)i + 0.25f,
                 (float)i + 0.5f, (float)i + 0.75f);
  }
  set_register(state.output_regs, 0, 100.0f, 101.0f, 102.0f, 103.0f);

  Nv2aVshStep step;
  make_mov(&step, NV2ART_TEMPORARY, 13);
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 0);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_zero_register(state.output_regs, 0);

  make_mov(&step, NV2ART_TEMPORARY, 15);
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 0);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_zero_register(state.output_regs, 0);

  // r12 reads alias the oPos output register, as on hardware.
  make_mov(&step, NV2ART_TEMPORARY, 12);
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 0);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  BOOST_TEST(state.output_regs[0] == 0.0f);

  state.output_regs[0] = 100.0f;
  state.output_regs[1] = 101.0f;
  state.output_regs[2] = 102.0f;
  state.output_regs[3] = 103.0f;
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_register(state.output_regs, 0, 100.0f, 101.0f, 102.0f, 103.0f);
}

BOOST_AUTO_TEST_CASE(write_past_output_bank_is_dropped) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  set_register(state.input_regs, 0, 1.0f, 2.0f, 3.0f, 4.0f);
  for (uint32_t i = 0; i < 13; ++i) {
    set_register(state.output_regs, i, (float)i, (float)i + 0.25f,
                 (float)i + 0.5f, (float)i + 0.75f);
  }
  float before[13 * 4];
  memcpy(before, state.output_regs, sizeof(before));

  Nv2aVshStep step;
  make_mov(&step, NV2ART_INPUT, 0);
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 13);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_bank_unchanged(state.output_regs, before, 13);

  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 255);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_bank_unchanged(state.output_regs, before, 13);

  // o12 (oT3) is the last valid output target.
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 12);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_register(state.output_regs, 12, 1.0f, 2.0f, 3.0f, 4.0f);
}

BOOST_AUTO_TEST_CASE(write_past_temporary_bank_is_dropped) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  set_register(state.input_regs, 0, 1.0f, 2.0f, 3.0f, 4.0f);
  for (uint32_t i = 0; i < 12; ++i) {
    set_register(state.temp_regs, i, (float)i, (float)i + 0.25f,
                 (float)i + 0.5f, (float)i + 0.75f);
  }
  set_register(state.output_regs, 0, 50.0f, 51.0f, 52.0f, 53.0f);
  float before[12 * 4];
  memcpy(before, state.temp_regs, sizeof(before));
  float before_output[4];
  memcpy(before_output, state.output_regs, sizeof(before_output));

  Nv2aVshStep step;
  make_mov(&step, NV2ART_INPUT, 0);
  set_output(&step.mac.outputs[0], NV2ART_TEMPORARY, 12);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_bank_unchanged(state.temp_regs, before, 12);
  expect_bank_unchanged(state.output_regs, before_output, 1);

  set_output(&step.mac.outputs[0], NV2ART_TEMPORARY, 15);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_bank_unchanged(state.temp_regs, before, 12);
  expect_bank_unchanged(state.output_regs, before_output, 1);

  // r11 is the last writable temporary register.
  set_output(&step.mac.outputs[0], NV2ART_TEMPORARY, 11);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_register(state.temp_regs, 11, 1.0f, 2.0f, 3.0f, 4.0f);
}

BOOST_AUTO_TEST_CASE(write_past_context_bank_is_dropped) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  set_register(state.input_regs, 0, 1.0f, 2.0f, 3.0f, 4.0f);
  for (uint32_t i = 0; i < 192; ++i) {
    set_register(state.context_regs, i, (float)i, (float)i + 0.25f,
                 (float)i + 0.5f, (float)i + 0.75f);
  }
  float before[192 * 4];
  memcpy(before, state.context_regs, sizeof(before));

  Nv2aVshStep step;
  make_mov(&step, NV2ART_INPUT, 0);
  set_output(&step.mac.outputs[0], NV2ART_CONTEXT, 192);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_bank_unchanged(state.context_regs, before, 192);

  set_output(&step.mac.outputs[0], NV2ART_CONTEXT, 255);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_bank_unchanged(state.context_regs, before, 192);

  // c191 is the last valid context register.
  set_output(&step.mac.outputs[0], NV2ART_CONTEXT, 191);
  BOOST_TEST(nv2a_vsh_emu_apply(&state, &step));
  expect_register(state.context_regs, 191, 1.0f, 2.0f, 3.0f, 4.0f);
}

BOOST_AUTO_TEST_CASE(reserved_opcode_is_dropped) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  set_register(state.output_regs, 0, 10.0f, 11.0f, 12.0f, 13.0f);

  Nv2aVshStep step;
  clear_step(&step);
  step.mac.opcode = (Nv2aVshOpcode)32;
  set_output(&step.mac.outputs[0], NV2ART_OUTPUT, 0);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_register(state.output_regs, 0, 10.0f, 11.0f, 12.0f, 13.0f);
}

BOOST_AUTO_TEST_CASE(apply_reports_partially_dropped_step) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  set_register(state.input_regs, 0, 1.0f, 2.0f, 3.0f, 4.0f);

  // First output is valid and is applied; the second is out of range and is
  // dropped, so the step reports a drop while the valid write still happens.
  Nv2aVshStep step;
  make_mov(&step, NV2ART_INPUT, 0);
  set_output(&step.mac.outputs[0], NV2ART_TEMPORARY, 0);
  set_output(&step.mac.outputs[1], NV2ART_OUTPUT, 99);
  BOOST_TEST(!nv2a_vsh_emu_apply(&state, &step));
  expect_register(state.temp_regs, 0, 1.0f, 2.0f, 3.0f, 4.0f);
}

BOOST_AUTO_TEST_CASE(context_dirty_marks_both_slots_and_stays_in_bank) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  set_register(state.input_regs, 0, 1.0f, 2.0f, 3.0f, 4.0f);

  Nv2aVshStep steps[1];
  clear_step(&steps[0]);
  steps[0].mac.opcode = NV2AOP_MOV;
  set_input(&steps[0].mac.inputs[0], NV2ART_INPUT, 0);
  // A paired MAC operation can write two context registers; both are dirty.
  set_output(&steps[0].mac.outputs[0], NV2ART_CONTEXT, 5);
  set_output(&steps[0].mac.outputs[1], NV2ART_CONTEXT, 7);
  steps[0].ilu.opcode = NV2AOP_MOV;
  set_input(&steps[0].ilu.inputs[0], NV2ART_INPUT, 0);
  // Out-of-range ILU target must not touch context_dirty beyond c191.
  set_output(&steps[0].ilu.outputs[0], NV2ART_CONTEXT, 250);
  steps[0].is_final = true;

  Nv2aVshProgram program;
  program.steps = steps;

  // Pad the array so any out-of-bounds mark is observable as a corrupted
  // sentinel instead of undefined behavior.
  bool context_dirty[192 + 64];
  memset(context_dirty, 0, sizeof(context_dirty));

  nv2a_vsh_emu_execute_track_context_writes(&state, &program, context_dirty);

  BOOST_TEST(context_dirty[5]);
  BOOST_TEST(context_dirty[7]);
  BOOST_TEST(!context_dirty[250]);
  for (uint32_t i = 0; i < 192; ++i) {
    if (i == 5 || i == 7) {
      continue;
    }
    BOOST_TEST_INFO("in-range dirty bit " << i);
    BOOST_TEST(!context_dirty[i]);
  }
  for (uint32_t i = 192; i < 192 + 64; ++i) {
    BOOST_TEST_INFO("out-of-range sentinel " << i);
    BOOST_TEST(!context_dirty[i]);
  }
  expect_register(state.context_regs, 5, 1.0f, 2.0f, 3.0f, 4.0f);
  expect_register(state.context_regs, 7, 1.0f, 2.0f, 3.0f, 4.0f);
}

BOOST_AUTO_TEST_CASE(context_dirty_tracks_ilu_and_rejects_mac_out_of_range) {
  Nv2aVshCPUFullExecutionState full_state;
  Nv2aVshExecutionState state =
      nv2a_vsh_emu_initialize_full_execution_state(&full_state);
  set_register(state.input_regs, 0, 1.0f, 2.0f, 3.0f, 4.0f);

  Nv2aVshStep steps[1];
  clear_step(&steps[0]);
  steps[0].mac.opcode = NV2AOP_MOV;
  set_input(&steps[0].mac.inputs[0], NV2ART_INPUT, 0);
  set_output(&steps[0].mac.outputs[0], NV2ART_CONTEXT, 192);
  steps[0].ilu.opcode = NV2AOP_MOV;
  set_input(&steps[0].ilu.inputs[0], NV2ART_INPUT, 0);
  set_output(&steps[0].ilu.outputs[0], NV2ART_CONTEXT, 8);
  steps[0].is_final = true;

  Nv2aVshProgram program;
  program.steps = steps;

  bool context_dirty[192 + 64];
  memset(context_dirty, 0, sizeof(context_dirty));

  nv2a_vsh_emu_execute_track_context_writes(&state, &program, context_dirty);

  BOOST_TEST(context_dirty[8]);
  BOOST_TEST(!context_dirty[192]);
  for (uint32_t i = 192; i < 192 + 64; ++i) {
    BOOST_TEST_INFO("out-of-range sentinel " << i);
    BOOST_TEST(!context_dirty[i]);
  }
}

BOOST_AUTO_TEST_SUITE_END()
