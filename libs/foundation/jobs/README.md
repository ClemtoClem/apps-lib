# foundation.jobs

Exécution parallèle sur la bibliothèque standard C++23 : pool de `std::jthread` à trois
priorités, `ParallelFor` à lots atomiques, `WaitGroup`, file MPSC `Channel<T>` et valeur
calculée en arrière-plan `AsyncValue<T>`. Espace de noms `jobs`.

## `ThreadPool`

```cpp
#include <jobs/jobs.hpp>

jobs::ThreadPool pool;                        // 0 → nbre de cœurs − 1 (min 1)
pool.Submit([] { /* tâche */ }, jobs::Priority::High);
pool.SubmitBatch(taches);
pool.WaitIdle();
// jobs::ThreadPool::Global() : pool partagé du programme
```

## `ParallelFor`

Distribue dynamiquement des lots (le thread appelant participe) ; le lambda accepte soit un
index `(size_t i)`, soit une plage `(size_t first, size_t last)`.

```cpp
std::vector<Position> pos(n);
jobs::ParallelFor(pool, 0, pos.size(), 8192, [&](size_t i) {
    pos[i].x += 1.0f;
});
```

## `WaitGroup`, `Channel`, `AsyncValue`

```cpp
jobs::WaitGroup wg;
for (int i = 0; i < 8; ++i) {
    wg.Add();
    pool.Submit([&wg, i] { /* ... */ wg.Done(); });
}
wg.Wait();

jobs::Channel<int> results;
results.Push(1);
std::vector<int> out;
results.Drain(out);                            // vide la file (MPSC)

jobs::AsyncValue<std::string> value;
value.Request(pool, [](std::stop_token stop) {
    return std::string("récent");              // annulable via stop
});
pool.WaitIdle();
if (value.Poll()) {                            // nouveau résultat prêt
    const std::string *s = value.Get();
}
```

`AsyncValue` retient uniquement la dernière requête : une nouvelle demande annule la
précédente (utilisé par la mise en page de `engine.document`).

## Tests

```sh
cpp-maker test foundation.jobs
```
