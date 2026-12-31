"""Matières partagées par tous les modèles de MUTE : usées, mates, peu saturées."""

PALETTE = {
    # Métaux
    "Steel": dict(kind="pbr", color="#8b929a", accent="#5f666e", pattern="brushed", scale=0.7, roughness=0.42, metallic=0.85),
    "DarkSteel": dict(kind="pbr", color="#454b52", accent="#2f343a", pattern="brushed", scale=0.8, roughness=0.5, metallic=0.75),
    "Rust": dict(kind="pbr", color="#7d4a2c", accent="#3f2a20", pattern="stone", scale=0.8, roughness=0.92, metallic=0.25, bump=0.004),
    "Brass": dict(kind="pbr", color="#a8843f", accent="#6d5326", pattern="brushed", scale=0.4, roughness=0.36, metallic=0.9),
    "Gold": dict(kind="pbr", color="#d6a83a", accent="#a3781f", pattern="brushed", scale=0.4, roughness=0.26, metallic=1.0),
    "PaintGreen": dict(kind="pbr", color="#4f6354", accent="#3c4b40", pattern="concrete", scale=1.2, roughness=0.6, metallic=0.2),
    "PaintBlue": dict(kind="pbr", color="#3f5468", accent="#2e3e4e", pattern="concrete", scale=1.2, roughness=0.58, metallic=0.2),
    "PaintRed": dict(kind="pbr", color="#7c3029", accent="#57221d", pattern="concrete", scale=1.0, roughness=0.55, metallic=0.2),
    "PaintYellow": dict(kind="pbr", color="#b08a2e", accent="#7d611f", pattern="concrete", scale=1.0, roughness=0.6, metallic=0.2),
    "PaintWhite": dict(kind="pbr", color="#c3c6c2", accent="#a2a49e", pattern="concrete", scale=1.4, roughness=0.5, metallic=0.05),
    "PaintGrey": dict(kind="pbr", color="#83888a", accent="#686d70", pattern="concrete", scale=1.2, roughness=0.6, metallic=0.2),
    # Bois
    "Oak": dict(kind="pbr", color="#8a6239", accent="#5d3f22", pattern="wood", scale=0.9, roughness=0.55, bump=0.002),
    "DarkWood": dict(kind="pbr", color="#4b3222", accent="#2f1f15", pattern="wood", scale=0.9, roughness=0.5, bump=0.002),
    "Pine": dict(kind="pbr", color="#a98456", accent="#7b5c38", pattern="planks", scale=0.8, roughness=0.8, bump=0.004),
    "Laminate": dict(kind="pbr", color="#a59d8e", accent="#8d8576", pattern="wood", scale=1.2, roughness=0.42),
    # Minéral
    "Marble": dict(kind="pbr", color="#c9c5bb", accent="#8f8b83", pattern="marble", scale=1.4, roughness=0.28),
    "Plaster": dict(kind="pbr", color="#b7b1a4", accent="#978f81", pattern="stone", scale=1.4, roughness=0.92, bump=0.003),
    "Concrete": dict(kind="pbr", color="#77787a", accent="#5a5b5d", pattern="concrete", scale=1.6, roughness=0.92, bump=0.004),
    "BrickRed": dict(kind="pbr", color="#7d4636", accent="#8d877c", pattern="brick", scale=0.9, roughness=0.92, bump=0.01),
    "Porcelain": dict(kind="pbr", color="#d8d6ce", roughness=0.18),
    "Ceramic": dict(kind="pbr", color="#d9cfb8", accent="#4d6b86", pattern="marble", scale=0.5, roughness=0.2),
    # Souples
    "Fabric": dict(kind="pbr", color="#59636b", accent="#444c53", pattern="fabric", scale=0.35, roughness=0.95, bump=0.002),
    "FabricRed": dict(kind="pbr", color="#6b3632", accent="#4d2724", pattern="fabric", scale=0.35, roughness=0.95, bump=0.002),
    "Linen": dict(kind="pbr", color="#b2ab9a", accent="#928b7a", pattern="fabric", scale=0.4, roughness=0.95, bump=0.002),
    "Leather": dict(kind="pbr", color="#3d2d25", accent="#2a1f1a", pattern="concrete", scale=0.4, roughness=0.5, bump=0.001),
    "Rubber": dict(kind="pbr", color="#232527", roughness=0.85),
    "Plastic": dict(kind="pbr", color="#33383d", roughness=0.5),
    "PlasticLight": dict(kind="pbr", color="#a8a89f", roughness=0.5),
    "Cardboard": dict(kind="pbr", color="#96754f", accent="#7b5e3e", pattern="stripes", scale=0.12, roughness=0.95),
    "Paper": dict(kind="pbr", color="#c9c3b2", accent="#a8a08c", pattern="stripes", scale=0.05, roughness=0.95),
    # Végétal
    "Leaf": dict(kind="pbr", color="#46592f", accent="#2e3d20", pattern="stripes", scale=0.08, roughness=0.75),
    "Soil": dict(kind="pbr", color="#3a2e24", accent="#261e18", pattern="stone", scale=0.4, roughness=1.0, bump=0.01),
    # Verre et lumière
    "Glass": dict(kind="glass", color="#9fb6b8", opacity=0.3, roughness=0.06),
    "ClearGlass": dict(kind="glass", color="#3c484a", opacity=0.14, roughness=0.05),  # vitrages de meuble
    "DarkGlass": dict(kind="pbr", color="#11161a", roughness=0.08, metallic=0.2),
    "Cyan": dict(kind="glass", color="#66d2e6", opacity=0.5, roughness=0.05),
    "GreenLiquid": dict(kind="glass", color="#6fbf6a", opacity=0.55, roughness=0.1),
    "Tube": dict(kind="emissive", color="#dfe9f0", strength=1.0),
    "ExitGreen": dict(kind="emissive", color="#36d07a", strength=1.0),
    "Screen": dict(kind="emissive", color="#3f8f86", strength=0.6),
    "LedRed": dict(kind="emissive", color="#ff4030", strength=1.0),
    "LedAmber": dict(kind="emissive", color="#ffae3a", strength=1.0),
    # Robots : la teinte de `Accent` est remplacée par la couleur du joueur
    "Accent": dict(kind="pbr", color="#c98a2c", accent="#a06c20", pattern="concrete", scale=0.7, roughness=0.5, metallic=0.2),
    "Lens": dict(kind="emissive", color="#cfe8ff", strength=1.0),
    # Créatures
    "PaleSkin": dict(kind="pbr", color="#a39a8c", accent="#7f7568", pattern="marble", scale=0.9, roughness=0.6, bump=0.002),
    "GreySkin": dict(kind="pbr", color="#5b5a5c", accent="#403f43", pattern="concrete", scale=0.7, roughness=0.55, bump=0.004),
    "DarkSkin": dict(kind="pbr", color="#2c2a2d", accent="#1c1b1e", pattern="concrete", scale=0.5, roughness=0.5, bump=0.004),
    "Bone": dict(kind="pbr", color="#b9ad95", accent="#8d8069", pattern="marble", scale=0.4, roughness=0.5),
    "Fur": dict(kind="pbr", color="#6a5a48", accent="#4b3f32", pattern="grass", scale=0.2, roughness=1.0, bump=0.008),
    "Wing": dict(kind="pbr", color="#8d8470", accent="#5c5340", pattern="marble", scale=0.5, roughness=0.85),
    "Shroud": dict(kind="pbr", color="#17181c", accent="#0d0e11", pattern="fabric", scale=0.3, roughness=1.0, bump=0.003),
    "Eye": dict(kind="emissive", color="#ffd9a0", strength=1.0),
    "EyePale": dict(kind="emissive", color="#b8d8e8", strength=1.0),
}
