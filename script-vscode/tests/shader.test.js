// Vérifications rapides de l'analyseur GLSL (.frag / .vert) sans VS Code.
// Usage : node tests/shader.test.js  (après compilation TypeScript)
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const { analyzeShader } = require('../out/lang/shader.js');

const run = (src, stage = 'frag', options = {}) => analyzeShader(src, stage, options);
const messages = (diags) => diags.map(d => `${d.line}:${d.col} ${d.message}`).join(' | ');
const has = (src, stage, pattern, severity, options = {}) => {
    const diags = run(src, stage, options);
    assert(
        diags.some(d => pattern.test(d.message) && (!severity || d.severity === severity)),
        `attendu ${pattern} (${severity ?? 'toutes'}) pour :\n${src}\nobtenu : ${messages(diags) || '(aucun diagnostic)'}`
    );
};

const validFrag = `#version 450
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
layout(set = 2, binding = 0) uniform sampler2D tex;
layout(set = 3, binding = 0) uniform Params { vec4 color; float time; };
const float kScale = 2.0;
float helper(vec2 uv) { return texture(tex, uv).r * kScale; }
void main() {
    for (int i = 0; i < 4; ++i) {
        if (i == 2) continue;
        outColor = vec4(color.rgb * helper(vUv + vec2(float(i)) * time), 1.0);
    }
}`;
assert.strictEqual(run(validFrag).length, 0, messages(run(validFrag)));

const validVert = `#version 450
layout(location = 0) in vec3 inPos;
layout(set = 1, binding = 0) uniform Matrices { mat4 mvp; };
layout(location = 0) out vec3 vPos;
void main() {
    vPos = inPos;
    gl_Position = mvp * vec4(inPos, 1.0);
}`;
assert.strictEqual(run(validVert, 'vert').length, 0, messages(run(validVert, 'vert')));

assert.strictEqual(run(`#version 450\n#include "inc.glsl"\nvoid main() { outColor = helper(); }`).length, 0, 'include valide sans faux positifs');
has(`#version 450\n#include "nope.glsl"\nvoid main() { }`, 'frag', /fichier inclus introuvable/, 'error', { includeExists: () => false });
has(`#version 450\nvoid main() { float x = 1.0\n return; }`, 'frag', /point-virgule manquant/);
has(`#version 450\nvoid main() { float x = 1.0\n float y = 2.0; }`, 'frag', /point-virgule manquant/);
has(`#version 450\nuniform vec4 x\nvoid main() { }`, 'frag', /point-virgule manquant avant la fonction/);
has(`#version 450\nvoid main() { float x = 1.0; x = x + 1.0\n x = x + 2.0; }`, 'frag', /point-virgule manquant|opérateur ou point-virgule/);
has(`#version 450\nvoid main() { float a = b + 1.0; }`, 'frag', /identifiant non déclaré « b »/);
has(`#version 450\nvoid main() { float a = foo(1.0); }`, 'frag', /fonction inconnue « foo »/);
has(`#version 450\nvoid main() { vce3 a = vec3(1.0); }`, 'frag', /type inconnu « vce3 »/);
has(`#version 450\nfloat helper() { return 1.0; }`, 'frag', /fonction « main » manquante/);
has(`#version 450\nint main() { return 0; }`, 'frag', /« main » doit renvoyer void/);
has(`#version 450\nvoid main() { float a = 1.0;`, 'frag', /« \{ » non fermée/);
has(`void main() { }`, 'frag', /« #version » absente/, 'warning');
has(`void main() { }\n#version 450`, 'frag', /« #version » doit être la première directive/);
has(`#version 450\n#foo bar\nvoid main() { }`, 'frag', /directive de préprocesseur inconnue/);
has(`#version 450\n#ifdef FOO\nvoid main() { }`, 'frag', /sans « #endif »/);
has(`#version 450\nvoid main() { discard; }`, 'vert', /« discard » n’est autorisé que dans un shader de fragment/);
has(`#version 450\nlayout() in vec3 p;\nvoid main() { gl_Position = vec4(p, 1.0); }`, 'vert', /« layout\(\) » vide/);
has(`#version 450\nvoid main() { float a = 1.0; float a = 2.0; }`, 'frag', /redéclaration de « a »/);
has(`#version 450\nfloat f() { return 1.0; }\nfloat f() { return 2.0; }\nvoid main() { }`, 'frag', /redéfinition de la fonction « f »/);
has(`#version 450\nvoid main() { return 1.0; }`, 'frag', /ne retourne pas de valeur/);
has(`#version 450\nvoid main() { break; }`, 'frag', /« break » en dehors d'une boucle/);
has(`#version 450\nvoid main() { float a = 12abc; }`, 'frag', /nombre mal formé/);
has(`#version 450\n/* commentaire ouvert\nvoid main() { }`, 'frag', /commentaire de bloc non terminé/);
has(`#version 450\n#extension GL_x : maybe\nvoid main() { }`, 'frag', /directive « #extension » invalide/);
has(`#version 450\nvoid main() { float a = gl_Foo; }`, 'frag', /variable intégrée inconnue/);

// Tous les shaders du dépôt doivent être propres (hors erreurs volontaires).
const repo = path.resolve(__dirname, '..', '..');
function walk(dir, out = []) {
    for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
        if (e.name === 'node_modules' || e.name === '.git' || e.name === 'out') continue;
        const p = path.join(dir, e.name);
        if (e.isDirectory()) walk(p, out);
        else if (p.endsWith('.frag') || p.endsWith('.vert')) out.push(p);
    }
    return out;
}
for (const file of walk(repo)) {
    const src = fs.readFileSync(file, 'utf8');
    const stage = file.endsWith('.frag') ? 'frag' : 'vert';
    const dir = path.dirname(file);
    const diags = analyzeShader(src, stage, {
        includeExists: (spec) => fs.existsSync(path.resolve(dir, spec)),
    });
    assert.strictEqual(diags.length, 0, `${path.relative(repo, file)} : ${messages(diags)}`);
}

// Grammaires TextMate : JSON valide et expressions régulières compilables.
const root = path.resolve(__dirname, '..');
for (const stage of ['frag', 'vert']) {
    const grammar = JSON.parse(fs.readFileSync(path.join(root, `syntaxes/${stage}.tmLanguage.json`), 'utf8'));
    assert.strictEqual(grammar.scopeName, `source.glsl.${stage}`);
    const check = (o) => {
        if (Array.isArray(o)) return o.forEach(check);
        if (!o || typeof o !== 'object') return;
        for (const [k, v] of Object.entries(o)) {
            if ((k === 'match' || k === 'begin' || k === 'end') && typeof v === 'string') new RegExp(v);
            else check(v);
        }
    };
    check(grammar);
}

console.log('shader.test.js : OK');
