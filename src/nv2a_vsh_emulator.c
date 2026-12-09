#include "nv2a_vsh_emulator.h"

#include <assert.h>
#include <string.h>

static const int32_t kNumContextRegisters = 192;

// clang format off
static Nv2aVshCpuFunc kDispatchTable[] = {
    NULL,
    nv2a_vsh_cpu_mov,
    nv2a_vsh_cpu_mul,
    nv2a_vsh_cpu_add,
    nv2a_vsh_cpu_mad,
    nv2a_vsh_cpu_dp3,
    nv2a_vsh_cpu_dph,
    nv2a_vsh_cpu_dp4,
    nv2a_vsh_cpu_dst,
    nv2a_vsh_cpu_min,
    nv2a_vsh_cpu_max,
    nv2a_vsh_cpu_slt,
    nv2a_vsh_cpu_sge,
    nv2a_vsh_cpu_arl,
    nv2a_vsh_cpu_rcp,
    nv2a_vsh_cpu_rcc,
    nv2a_vsh_cpu_rsq,
    nv2a_vsh_cpu_exp,
    nv2a_vsh_cpu_log,
    nv2a_vsh_cpu_lit,
};
// clang format on

// Copies bit patterns so that NaN payloads are preserved. Negation only flips
// the sign bit, as it does on hardware.
static inline void set_register(float* out, const float* in,
                                const uint8_t* swizzle, bool negate) {
  uint32_t sign = negate ? 0x80000000u : 0;
  const uint8_t* end = swizzle + 4;
  for (; swizzle != end; ++swizzle, ++out) {
    uint32_t bits;
    memcpy(&bits, in + *swizzle, sizeof(bits));
    bits ^= sign;
    memcpy(out, &bits, sizeof(bits));
  }
}

static inline void fetch_value(float* out, const Nv2aVshExecutionState* state,
                               const Nv2aVshInput* input) {
  static const float zero_input[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
  const float* in;

  switch (input->type) {
    default:
      assert(!"Invalid input type");

    case NV2ART_TEMPORARY:
      if (input->index == 12) {
        in = state->output_regs;
      } else if (input->index < 12) {
        in = &state->temp_regs[input->index * 4];
      } else {
        // Guest transform programs are untrusted input. The hardware drops
        // out-of-range register reads; never index past the scratch file.
        in = zero_input;
      }
      break;

    case NV2ART_INPUT:
      in = (input->index < 16) ? &state->input_regs[input->index * 4] : zero_input;
      break;

    case NV2ART_CONTEXT: {
      int64_t offset = input->index;
      if (input->is_relative) {
        float address = state->address_reg[0];
        // Also rejects NaN, which cannot be safely converted to an integer.
        if (address >= -kNumContextRegisters &&
            address < kNumContextRegisters) {
          offset += (int64_t)address;
        } else {
          offset = -1;
        }
      }
      // Reads outside of the constant file return zero on hardware.
      if (offset < 0 || offset >= kNumContextRegisters) {
        static const float kZero[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        in = kZero;
      } else {
        in = &state->context_regs[offset * 4];
      }
    } break;
  }

  set_register(out, in, input->swizzle, input->is_negated);
}

// Writes to oFog assign the most significant masked component of the result to
// oFog.x (e.g., writing to oFog.yzw sets x to the y component of the result).
static inline void apply_fog_writemask(float* outreg, const float* result,
                                       Nv2aVshWritemask writemask) {
  if (writemask & NV2AWM_X) {
    return;
  }
  if (writemask & NV2AWM_Y) {
    outreg[0] = result[1];
  } else if (writemask & NV2AWM_Z) {
    outreg[0] = result[2];
  } else if (writemask & NV2AWM_W) {
    outreg[0] = result[3];
  }
}

// Applies a single operation. Returns false when the operation (or one of its
// output writes) was dropped because it encoded a reserved opcode or targeted a
// register outside the executor's register file, so callers can detect that the
// guest program was rejected instead of assuming the step took effect.
static inline bool apply_operation(Nv2aVshExecutionState* state,
                                   const Nv2aVshOperation* op,
                                   const float* inputs) {
  if (op->opcode == NV2AOP_NOP) {
    return true;
  }

  // Guest transform programs are untrusted input. The hardware decoder drops
  // reserved opcode encodings; never index the dispatch table out of range
  // (a corrupted/stale step used to call an arbitrary pointer here).
  if ((uint32_t)op->opcode >=
      sizeof(kDispatchTable) / sizeof(kDispatchTable[0])) {
    return false;
  }

  float result[4];
  kDispatchTable[op->opcode](result, inputs);

  bool applied = true;
  const Nv2aVshOutput* out = op->outputs;
  for (uint32_t i = 0; i < 2; ++i, ++out) {
    float* outreg;
    switch (out->type) {
      case NV2ART_INPUT:
        assert(!"Attempt to write to input register.");
        applied = false;
        continue;

      case NV2ART_NONE:
        continue;

      case NV2ART_OUTPUT:
        assert(out->index < 13 && "Invalid result register target.");
        if (out->index >= 13) {
          // Untrusted program index: drop the write instead of overflowing the
          // caller-provided scratch register file (asserts are compiled out in
          // release builds).
          applied = false;
          continue;
        }
        outreg = &state->output_regs[out->index * 4];
        break;

      case NV2ART_TEMPORARY:
        assert(out->index < 12 && "Invalid temp register target.");
        if (out->index >= 12) {
          applied = false;
          continue;
        }
        outreg = &state->temp_regs[out->index * 4];
        break;

      case NV2ART_CONTEXT:
        assert(out->index < (uint32_t)kNumContextRegisters &&
               "Invalid context register target.");
        if (out->index >= (uint32_t)kNumContextRegisters) {
          applied = false;
          continue;
        }
        outreg = &state->context_regs[out->index * 4];
        break;

      case NV2ART_ADDRESS:
        outreg = state->address_reg;
        break;

      default:
        assert(!"Invalid output type");
        return false;
    }

    if (out->writemask & NV2AWM_X) {
      outreg[0] = result[0];
    }
    if (out->writemask & NV2AWM_Y) {
      outreg[1] = result[1];
    }
    if (out->writemask & NV2AWM_Z) {
      outreg[2] = result[2];
    }
    if (out->writemask & NV2AWM_W) {
      outreg[3] = result[3];
    }

    if (out->type == NV2ART_OUTPUT && out->index == NV2AOR_FOG_COORD) {
      apply_fog_writemask(outreg, result, out->writemask);
    }
  }

  return applied;
}

static inline void prepare_inputs(float* mac_inputs, float* ilu_input,
                                  Nv2aVshExecutionState* state,
                                  const Nv2aVshStep* step) {
  // Copy the inputs for both operations first to prevent introducing order
  // dependent behavior.
  if (step->mac.opcode) {
    for (uint32_t i = 0; i < 3; ++i) {
      if (step->mac.inputs[i].type == NV2ART_NONE) {
        break;
      }
      fetch_value(&mac_inputs[i * 4], state, &step->mac.inputs[i]);
    }
  }
  if (step->ilu.opcode) {
    fetch_value(ilu_input, state, &step->ilu.inputs[0]);
  }
}

static inline bool apply(Nv2aVshExecutionState* state,
                         const Nv2aVshStep* step) {
  float mac_inputs[3 * 4];
  float ilu_input[4];
  prepare_inputs(mac_inputs, ilu_input, state, step);

  bool applied = true;
  if (step->mac.opcode) {
    if (!apply_operation(state, &step->mac, mac_inputs)) {
      applied = false;
    }
  }
  if (step->ilu.opcode) {
    if (!apply_operation(state, &step->ilu, ilu_input)) {
      applied = false;
    }
  }
  return applied;
}

// Marks the context registers written by one operation. Guest programs can
// encode indices outside the 192-entry context file; a rejected write must not
// be able to touch memory beyond the caller-provided dirty array, so the same
// bound the executor applies to the write is applied here independently.
static inline void mark_context_writes(const Nv2aVshOperation* op,
                                       bool* context_dirty) {
  for (uint32_t i = 0; i < 2; ++i) {
    const Nv2aVshOutput* out = &op->outputs[i];
    if (out->type == NV2ART_CONTEXT &&
        out->index < (uint32_t)kNumContextRegisters) {
      context_dirty[out->index] = true;
    }
  }
}

static inline bool apply_track_context_writes(Nv2aVshExecutionState* state,
                                              const Nv2aVshStep* step,
                                              bool* context_dirty) {
  float mac_inputs[3 * 4];
  float ilu_input[4];
  prepare_inputs(mac_inputs, ilu_input, state, step);

  bool applied = true;
  if (step->mac.opcode) {
    if (!apply_operation(state, &step->mac, mac_inputs)) {
      applied = false;
    }
    mark_context_writes(&step->mac, context_dirty);
  }
  if (step->ilu.opcode) {
    if (!apply_operation(state, &step->ilu, ilu_input)) {
      applied = false;
    }
    mark_context_writes(&step->ilu, context_dirty);
  }
  return applied;
}

void nv2a_vsh_emu_execute(Nv2aVshExecutionState* state,
                          const Nv2aVshProgram* program) {
  assert(state);
  assert(program && program->steps);

  Nv2aVshStep* step = program->steps;
  while (true) {
    apply(state, step);
    if (step->is_final) {
      break;
    }
    ++step;
  }
}

void nv2a_vsh_emu_execute_track_context_writes(Nv2aVshExecutionState* state,
                                               const Nv2aVshProgram* program,
                                               bool* context_dirty) {
  assert(state);
  assert(program && program->steps);
  assert(context_dirty);

  Nv2aVshStep* step = program->steps;
  while (true) {
    apply_track_context_writes(state, step, context_dirty);
    if (step->is_final) {
      break;
    }
    ++step;
  }
}

bool nv2a_vsh_emu_apply(Nv2aVshExecutionState* state, const Nv2aVshStep* step) {
  return apply(state, step);
}
