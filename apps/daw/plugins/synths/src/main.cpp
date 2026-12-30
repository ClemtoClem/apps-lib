// Synthétiseurs : un fichier par instrument. Le soustractif est l'instrument natif « poly_synth ».
#include "additive.hpp"
#include "ambience.hpp"
#include "chip.hpp"
#include "fm.hpp"
#include "granular.hpp"
#include "singer.hpp"
#include "string_machine.hpp"
#include "wavetable.hpp"

DAW_PLUGIN(Fm, Wavetable, Granular, Additive, StringMachine, Singer, Chip, Ambience)
