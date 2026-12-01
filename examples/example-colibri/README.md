# example-colibri

Teaching app for **rigColibri**: docks a local AI chat window, deploys the pinned colibri runtime next to the exe, and downloads a model into the shared RigKit models folder on first use (File > Preferences > Models Dir to point elsewhere).

```bash
cmake -S packs/rigColibri/examples/example-colibri -B packs/rigColibri/examples/example-colibri/build
cmake --build packs/rigColibri/examples/example-colibri/build --target example-colibri
```

Open **Colibri**, list models, download one that fits, then chat. File tools can read/write `sample.py` under the user data folder (writes ask for Allow).
