#pragma once
/// Style général des widgets retenus de Sandbox, en CSS statique (chaîne compilée).
namespace sandbox {

inline constexpr const char *kUiCss = R"css(
:root {
  accent-color: #4a90ff;      /* bleu sandbox */
  widget-color: #242c42;
  widget-hover-color: #303a56;
  widget-active-color: #3e4a6c;
  titlebar-color: #141926;
}
.heading { font-size: 14px; font-weight: 700; color: #7fb0ff; }
.settingrow { padding: 7px 10px; border-radius: 8px; }
.settingrow:hover { background-color: rgba(255, 255, 255, 0.05); }
.settingrow .setting-title { font-weight: 600; }
.settingrow .setting-desc { color: #8a93a5; }
button { padding: 8px 16px; border-radius: 8px; font-weight: 500; }
button.primary { background-color: #4a90ff; color: #0c1218; }
button.primary:hover { background-color: #5ba2ff; }
/* Espaces de travail (en-tête, comme le Studio) : plats, l'actif à l'accent */
toggle.workspace { padding: 2px 12px; border-radius: 6px; background-color: rgba(0, 0, 0, 0); font-size: 13px; }
toggle.workspace:hover { background-color: #303a56; }
toggle.workspace:checked { background-color: #2a4f8f; color: #ffffff; }
/* Onglets du dock : compacts, l'onglet actif souligné à l'accent */
toggle.docktab { padding: 2px 8px; border-radius: 5px; background-color: rgba(0, 0, 0, 0); font-size: 12px; }
toggle.docktab:hover { background-color: #303a56; }
toggle.docktab:checked { background-color: #2a4f8f; color: #ffffff; }
.muted { color: #8a93a5; }
)css";

} // namespace sandbox
