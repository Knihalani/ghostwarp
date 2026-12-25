# A small language model on four cores

> Prototype result, not part of the engine. The interface `llm.h` is declared, and every call returns "not implemented".

Decoding one token reads all weights once, so memory bandwidth is the limit, not arithmetic. The prototype makes the weights smaller (about 4 bits, expanded inside a register) and does more per pass
(prompts in blocks, many sequences, guessed tokens that are checked). Tested with real weights of an open model with 0.5 billion parameters.

| | prototype, 4-bit | llama.cpp, 4-bit |
|---|---|---|
| perplexity (fp32: 20.15) | 22.1 to 22.8 | 23.2 |
| one stream | median 429 tokens/s | 128 to 132 |
| prompt of 512 tokens | 7,030 tokens/s | 1,288 to 1,433 |
| 64 streams | 3,391 to 3,713 tokens/s | 865 |

- With guessed continuations, editing a given text ran at 1,147 to 1,162 tokens/s, open text at 475 to 494. The output was bit-identical to plain decoding on all 18 prompts, which needs attention sums in
  a fixed order.
- One stream is above the bandwidth bound of a T4 with 16-bit weights (324 tokens/s) but below its bound with 4-bit weights (1,257). Prompts and many streams are far below a GPU.
- The quantiser was calibrated on the training part of the corpus whose test part measures quality; the 4-bit format of llama.cpp uses no calibration.

Did not work: finding the most likely token exactly by pruning (the bound keeps 95 % of the vocabulary), scaling channels by powers of two (worse quality).
