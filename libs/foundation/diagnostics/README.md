# foundation.diagnostics

Diagnostic d'application : assertions, traceur de performances par fil (format `.vcap`, lu par
l'application **Profiler**), et session d'auto-diagnostic (trace + journal + rapport de
plantage / blocage avec piles d'appels). Espaces de noms : `diagnostics`,
`diagnostics::trace`, `diagnostics::capture`, `diagnostics::session`.

## Assertions

```cpp
#include <diagnostics/assert.hpp>

DIAG_ASSERT(x > 0, "x doit être positif, reçu {}", x);   // active hors NDEBUG
bool ok = DIAG_VERIFY(p != nullptr, "pointeur nul");     // toujours évaluée, journalise
```

## Traceur (`trace.hpp`)

Un tampon par fil (blocs de 65 536 événements, verrou propre au fil), noms internés une fois
par site d'appel. Chaque macro coûte une lecture atomique quand la trace est inactive.

```cpp
#include <diagnostics/trace.hpp>

int main() {
    DIAG_THREAD_NAME("main");
    while (running) {
        DIAG_ZONE("Frame");
        { DIAG_ZONE("Update"); Update(); }
        DIAG_COUNTER("entities", world.EntityCount());
        DIAG_FRAME();
    }
}
```

Activation : `DIAG_TRACE_FILE=chemin.vcap` (et `DIAG_TRACE_DURATION`) dans l'environnement, ou
`diagnostics::trace::Start(path)`. Arrêt par `Stop()`, `SIGUSR2` ou à la sortie. Le format
`.vcap` (noms, puis par fil des événements à horodatage delta-varint, CRC-32) est relu par
`diagnostics::capture::Load`.

## Relecture (`capture.hpp`)

```cpp
#include <diagnostics/capture.hpp>

auto cap = diagnostics::capture::Load("capture.vcap");
if (cap.IsOk()) {
    const diagnostics::capture::Capture &c = cap.Value();
    // c.frames (horodatages), c.threads (zones empilées par fil), c.Name(id)
}
```

## Session (`session.hpp`)

```cpp
#include <diagnostics/session.hpp>

diagnostics::session::Options o;
o.app = "mon_jeu";
o.directory = diagnostics::session::DefaultDirectory();
std::string base = diagnostics::session::Start(o);
// … boucle de jeu instrumentée …
diagnostics::session::Stop();   // base + ".vcap", base + ".log", base + ".crash.txt"
```

## Tests

```sh
cpp-maker test foundation.diagnostics
```
