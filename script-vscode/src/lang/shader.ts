// Analyse statique légère de shaders GLSL (.frag / .vert) :
// jetons, directives de préprocesseur, délimiteurs, déclarations, portées,
// appels de fonctions et vérifications propres à l'étape (fragment / sommet).
// Objectif : diagnostics fiables sans faux positifs sur les shaders du dépôt,
// y compris ceux qui utilisent `#include` (les symboles inclus sont alors tolérés).

export type ShaderStage = 'frag' | 'vert';

export interface ShaderDiagnostic {
    message: string;
    line: number;     // 1-based
    col: number;      // 1-based
    endOffset: number; // 0-based exclusive
    severity: 'error' | 'warning';
}

export interface ShaderAnalyzeOptions {
    /** Vérifie l'existence d'un fichier inclus (relatif au shader). */
    includeExists?: (spec: string) => boolean;
}

// ── Vocabulaire GLSL 4.50 ────────────────────────────────────────────────

const CONTROL_KEYWORDS = new Set([
    'if', 'else', 'for', 'while', 'do', 'switch', 'case', 'default',
    'break', 'continue', 'return', 'discard', 'struct', 'true', 'false',
]);

const STATEMENT_KEYWORDS = new Set([
    'if', 'else', 'for', 'while', 'do', 'switch', 'case', 'default',
    'break', 'continue', 'return', 'discard', 'struct',
]);

const QUALIFIERS = new Set([
    'const', 'in', 'out', 'inout', 'uniform', 'buffer', 'shared', 'attribute',
    'varying', 'layout', 'precision', 'highp', 'mediump', 'lowp', 'flat',
    'smooth', 'noperspective', 'centroid', 'patch', 'sample', 'invariant',
    'precise', 'coherent', 'volatile', 'restrict', 'readonly', 'writeonly',
    'subroutine', 'nonuniformEXT',
]);

const BUILTIN_TYPES = (() => {
    const s = new Set([
        'void', 'bool', 'int', 'uint', 'float', 'double', 'atomic_uint',
        'vec2', 'vec3', 'vec4', 'ivec2', 'ivec3', 'ivec4',
        'uvec2', 'uvec3', 'uvec4', 'bvec2', 'bvec3', 'bvec4',
        'dvec2', 'dvec3', 'dvec4',
        'mat2', 'mat3', 'mat4', 'dmat2', 'dmat3', 'dmat4',
        'sampler', 'samplerShadow', 'subpassInput', 'subpassInputMS',
    ]);
    for (let c = 2; c <= 4; c++)
        for (let r = 2; r <= 4; r++) {
            s.add(`mat${c}x${r}`);
            s.add(`dmat${c}x${r}`);
        }
    const bases = ['1D', '2D', '3D', 'Cube', '2DRect', '1DArray', '2DArray', 'CubeArray', 'Buffer', '2DMS', '2DMSArray'];
    const shadows = ['1DShadow', '2DShadow', '3DShadow', 'CubeShadow', '2DRectShadow', '1DArrayShadow', '2DArrayShadow', 'CubeArrayShadow'];
    for (const b of bases) {
        for (const prefix of ['', 'i', 'u']) s.add(`${prefix}sampler${b}`);
        s.add(`image${b}`);
        for (const prefix of ['i', 'u']) s.add(`${prefix}image${b}`);
    }
    for (const sh of shadows) s.add(`sampler${sh}`);
    return s;
})();

const BUILTIN_VARIABLES_COMMON = [
    'gl_Position', 'gl_PointSize', 'gl_ClipDistance', 'gl_CullDistance',
    'gl_VertexID', 'gl_InstanceID', 'gl_VertexIndex', 'gl_InstanceIndex',
    'gl_DrawID', 'gl_BaseVertex', 'gl_BaseInstance', 'gl_PrimitiveID',
    'gl_Layer', 'gl_ViewportIndex', 'gl_ViewIndex', 'gl_InvocationID',
    'gl_TessCoord', 'gl_PatchVerticesIn', 'gl_NumWorkGroups',
    'gl_WorkGroupSize', 'gl_WorkGroupID', 'gl_LocalInvocationID',
    'gl_GlobalInvocationID', 'gl_LocalInvocationIndex',
];
const BUILTIN_VARIABLES_FRAG = [
    'gl_FragCoord', 'gl_FrontFacing', 'gl_PointCoord', 'gl_FragDepth',
    'gl_SampleID', 'gl_SamplePosition', 'gl_SampleMaskIn', 'gl_SampleMask',
    'gl_HelperInvocation', 'gl_FragStencilRefARB',
];
const BUILTIN_VARIABLES_VERT = [
    'gl_VertexIndex', 'gl_InstanceIndex', 'gl_VertexID', 'gl_InstanceID',
    'gl_DrawID', 'gl_BaseVertex', 'gl_BaseInstance', 'gl_Position',
    'gl_PointSize', 'gl_ClipDistance', 'gl_CullDistance',
];

const BUILTIN_FUNCTIONS = new Set([
    // angles / trigonométrie
    'radians', 'degrees', 'sin', 'cos', 'tan', 'asin', 'acos', 'atan',
    'sinh', 'cosh', 'tanh', 'asinh', 'acosh', 'atanh',
    // exponentielles / communes
    'pow', 'exp', 'log', 'exp2', 'log2', 'sqrt', 'inversesqrt',
    'abs', 'sign', 'floor', 'trunc', 'round', 'roundEven', 'ceil', 'fract',
    'mod', 'modf', 'min', 'max', 'clamp', 'mix', 'step', 'smoothstep',
    'isnan', 'isinf', 'floatBitsToInt', 'floatBitsToUint', 'intBitsToFloat',
    'uintBitsToFloat', 'fma', 'frexp', 'ldexp',
    // relationnelles / géométriques / matrices
    'lessThan', 'lessThanEqual', 'greaterThan', 'greaterThanEqual',
    'equal', 'notEqual', 'any', 'all', 'not',
    'length', 'distance', 'dot', 'cross', 'normalize', 'faceforward',
    'reflect', 'refract', 'matrixCompMult', 'outerProduct', 'transpose',
    'determinant', 'inverse',
    // textures
    'textureSize', 'textureQueryLod', 'textureQueryLevels', 'textureSamples',
    'texture', 'textureProj', 'textureLod', 'textureOffset',
    'textureProjOffset', 'textureLodOffset', 'textureProjLod',
    'textureProjLodOffset', 'textureGrad', 'textureGradOffset',
    'textureProjGrad', 'textureProjGradOffset', 'textureGather',
    'textureGatherOffset', 'textureGatherOffsets', 'texelFetch',
    'texelFetchOffset',
    // anciennes fonctions de texture (compatibilité)
    'texture1D', 'texture1DProj', 'texture1DLod', 'texture1DProjLod',
    'texture2D', 'texture2DProj', 'texture2DLod', 'texture2DProjLod',
    'texture3D', 'texture3DProj', 'texture3DLod', 'texture3DProjLod',
    'textureCube', 'textureCubeLod', 'shadow1D', 'shadow2D',
    // images / atomics
    'imageSize', 'imageSamples', 'imageLoad', 'imageStore',
    'imageAtomicAdd', 'imageAtomicMin', 'imageAtomicMax', 'imageAtomicAnd',
    'imageAtomicOr', 'imageAtomicXor', 'imageAtomicExchange',
    'imageAtomicCompSwap',
    'atomicAdd', 'atomicMin', 'atomicMax', 'atomicAnd', 'atomicOr',
    'atomicXor', 'atomicExchange', 'atomicCompSwap',
    // dérivées / interpolation
    'dFdx', 'dFdy', 'dFdxFine', 'dFdyFine', 'dFdxCoarse', 'dFdyCoarse',
    'fwidth', 'fwidthFine', 'fwidthCoarse',
    'interpolateAtCentroid', 'interpolateAtSample', 'interpolateAtOffset',
    // bruit / barrières / pack / bits
    'noise1', 'noise2', 'noise3', 'noise4',
    'barrier', 'memoryBarrier', 'memoryBarrierAtomicCounter',
    'memoryBarrierBuffer', 'memoryBarrierShared', 'memoryBarrierImage',
    'groupMemoryBarrier', 'memoryBarrierByRegion',
    'packUnorm2x16', 'packSnorm2x16', 'packUnorm4x8', 'packSnorm4x8',
    'unpackUnorm2x16', 'unpackSnorm2x16', 'unpackUnorm4x8',
    'unpackSnorm4x8', 'packHalf2x16', 'unpackHalf2x16',
    'packDouble2x32', 'unpackDouble2x32',
    'bitfieldExtract', 'bitfieldInsert', 'bitfieldReverse', 'bitCount',
    'findLSB', 'findMSB', 'uaddCarry', 'usubBorrow', 'umulExtended',
    'imulExtended', 'subpassLoad', 'subpassLoadMS',
    'EmitVertex', 'EndPrimitive', 'debugPrintfEXT',
]);

const BUILTIN_VARIABLES = (() => {
    const common = new Set(BUILTIN_VARIABLES_COMMON);
    return { common };
})();

interface Tok {
    kind: 'ident' | 'number' | 'string' | 'punct' | 'directive';
    text: string;
    line: number;   // 1-based
    col: number;    // 1-based
    offset: number; // 0-based
    end: number;    // 0-based exclusive
}

function makeDiag(tok: Tok, message: string, severity: ShaderDiagnostic['severity'] = 'error'): ShaderDiagnostic {
    return { message, line: tok.line, col: tok.col, endOffset: tok.end, severity };
}

function pointDiag(line: number, col: number, offset: number, message: string, severity: ShaderDiagnostic['severity'] = 'error'): ShaderDiagnostic {
    return { message, line, col, endOffset: offset, severity };
}

// ── Lexeur ───────────────────────────────────────────────────────────────

function tokenize(src: string, diags: ShaderDiagnostic[]): { tokens: Tok[]; directives: Tok[] } {
    const tokens: Tok[] = [];
    const directives: Tok[] = [];
    let i = 0, line = 1, col = 1;

    const adv = (n = 1) => {
        for (let k = 0; k < n && i < src.length; k++) {
            if (src[i] === '\n') { line++; col = 1; } else { col++; }
            i++;
        }
    };
    const push = (kind: Tok['kind'], startI: number, startL: number, startC: number, endI = i) => {
        const tok: Tok = { kind, text: src.slice(startI, endI), line: startL, col: startC, offset: startI, end: endI };
        if (kind === 'directive') directives.push(tok); else tokens.push(tok);
    };

    while (i < src.length) {
        const c = src[i];

        // Espaces
        if (c === ' ' || c === '\t' || c === '\r' || c === '\n') { adv(); continue; }

        // Commentaire ligne
        if (c === '/' && src[i + 1] === '/') {
            while (i < src.length && src[i] !== '\n') adv();
            continue;
        }
        // Commentaire bloc
        if (c === '/' && src[i + 1] === '*') {
            const sl = line, sc = col, so = i;
            adv(2);
            let closed = false;
            while (i < src.length) {
                if (src[i] === '*' && src[i + 1] === '/') { adv(2); closed = true; break; }
                adv();
            }
            if (!closed)
                diags.push(pointDiag(sl, sc, so, 'commentaire de bloc non terminé', 'error'));
            continue;
        }

        // Directive de préprocesseur (# en début de ligne, espaces avant autorisés)
        if (c === '#') {
            const startI = i, startL = line, startC = col;
            // Vérifie qu'il n'y a que des espaces/tabulations avant # sur la ligne.
            let ls = i - 1;
            let onlyWs = true;
            while (ls >= 0 && src[ls] !== '\n') {
                if (src[ls] !== ' ' && src[ls] !== '\t' && src[ls] !== '\r') { onlyWs = false; break; }
                ls--;
            }
            if (onlyWs) {
                while (i < src.length && src[i] !== '\n') {
                    if (src[i] === '\\' && src[i + 1] === '\n') { adv(2); continue; }
                    adv();
                }
                let endI = i;
                while (endI > startI && (src[endI - 1] === '\r' || src[endI - 1] === ' ' || src[endI - 1] === '\t')) endI--;
                push('directive', startI, startL, startC, endI);
                continue;
            }
        }

        const sL = line, sC = col, sI = i;

        // Chaîne (principalement #include; GLSL n'a pas de chaînes hors préprocesseur)
        if (c === '"') {
            adv();
            let closed = false;
            while (i < src.length && src[i] !== '\n') {
                if (src[i] === '\\') { adv(2); continue; }
                if (src[i] === '"') { adv(); closed = true; break; }
                adv();
            }
            if (!closed) diags.push(pointDiag(sL, sC, sI, 'chaîne non terminée', 'error'));
            push('string', sI, sL, sC);
            continue;
        }

        // Nombre (entier, hexadécimal, flottant, suffixes u/f/lf)
        if ((c >= '0' && c <= '9') || (c === '.' && src[i + 1] >= '0' && src[i + 1] <= '9')) {
            if (c === '0' && (src[i + 1] === 'x' || src[i + 1] === 'X')) {
                adv(2);
                while (i < src.length && /[0-9a-fA-F]/.test(src[i])) adv();
                if (src[i] === 'u' || src[i] === 'U') adv();
            } else {
                while (i < src.length && /[0-9]/.test(src[i])) adv();
                if (src[i] === '.') {
                    adv();
                    while (i < src.length && /[0-9]/.test(src[i])) adv();
                }
                if (src[i] === 'e' || src[i] === 'E') {
                    const saveI = i, saveL = line, saveC = col;
                    adv();
                    if (src[i] === '+' || src[i] === '-') adv();
                    if (/[0-9]/.test(src[i] || '')) { while (i < src.length && /[0-9]/.test(src[i])) adv(); }
                    else { i = saveI; line = saveL; col = saveC; }
                }
                if (src[i] === 'f' || src[i] === 'F' || src[i] === 'u' || src[i] === 'U') adv();
                else if ((src[i] === 'l' || src[i] === 'L') && (src[i + 1] === 'f' || src[i + 1] === 'F')) adv(2);
                else if (src[i] === 'l' || src[i] === 'L') adv();
            }
            // Un identifiant ne doit pas coller au nombre (ex. 12abc).
            if (/[A-Za-z_]/.test(src[i] || '')) {
                while (/[A-Za-z0-9_]/.test(src[i] || '')) adv();
                diags.push(pointDiag(sL, sC, sI, `nombre mal formé « ${src.slice(sI, i)} »`, 'error'));
            }
            push('number', sI, sL, sC);
            continue;
        }

        // Identifiant
        if (/[A-Za-z_]/.test(c)) {
            while (i < src.length && /[A-Za-z0-9_]/.test(src[i])) adv();
            push('ident', sI, sL, sC);
            continue;
        }

        // Opérateurs multi-caractères
        const three = src.slice(i, i + 3);
        const two = src.slice(i, i + 2);
        const ops3 = ['<<=', '>>='];
        const ops2 = ['++', '--', '+=', '-=', '*=', '/=', '%=', '<<', '>>', '<=', '>=', '==', '!=', '&&', '||', '^^', '&=', '|=', '^='];
        if (ops3.includes(three)) { adv(3); push('punct', sI, sL, sC); continue; }
        if (ops2.includes(two)) { adv(2); push('punct', sI, sL, sC); continue; }

        if ('(){}[];,.?:+-*/%=<>!&|^~'.includes(c)) {
            adv();
            push('punct', sI, sL, sC);
            continue;
        }

        diags.push(pointDiag(sL, sC, sI, `caractère inattendu « ${c} »`, 'error'));
        adv();
    }

    return { tokens, directives };
}

// ── Analyse ──────────────────────────────────────────────────────────────

export function analyzeShader(src: string, stage: ShaderStage, options: ShaderAnalyzeOptions = {}): ShaderDiagnostic[] {
    const diags: ShaderDiagnostic[] = [];
    const { tokens, directives } = tokenize(src, diags);
    const macros = new Set<string>();
    let hasInclude = false;

    // 1) Directives de préprocesseur
    let versionTok: Tok | undefined, versionLine = '';
    let sawVersion = false;
    const ifStack: { tok: Tok; seenElse: boolean }[] = [];
    for (let di = 0; di < directives.length; di++) {
        const d = directives[di];
        const m = d.text.match(/^#\s*([A-Za-z_]\w*)(.*)$/s);
        if (!m) {
            diags.push(makeDiag(d, 'directive de préprocesseur mal formée'));
            continue;
        }
        const name = m[1];
        const rest = m[2].trim();
        const noComment = d.text.replace(/\/\/.*$/, '').trim();
        switch (name) {
            case 'version': {
                if (sawVersion) { diags.push(makeDiag(d, 'directive « #version » en double')); break; }
                sawVersion = true;
                versionTok = d;
                versionLine = noComment;
                if (di > 0 || tokens.some(t => t.offset < d.offset))
                    diags.push(makeDiag(d, '« #version » doit être la première directive du shader'));
                const vm = noComment.match(/^#\s*version\s+(\d+)(?:\s+(core|compatibility|es))?$/);
                if (!vm) {
                    diags.push(makeDiag(d, 'directive « #version » invalide (ex. #version 450)'));
                } else {
                    const n = Number(vm[1]);
                    if (n < 100 || n > 460)
                        diags.push(makeDiag(d, `version GLSL inhabituelle : ${n}`));
                }
                break;
            }
            case 'extension': {
                if (!/^#\s*extension\s+[A-Za-z_]\w*\s*:\s*(require|enable|warn|disable)\s*$/.test(noComment))
                    diags.push(makeDiag(d, 'directive « #extension » invalide (ex. #extension GL_ARB_x : enable)'));
                break;
            }
            case 'define': {
                const dm = rest.match(/^([A-Za-z_]\w*)/);
                if (!dm) diags.push(makeDiag(d, '« #define » : nom de macro attendu'));
                else macros.add(dm[1]);
                break;
            }
            case 'undef': {
                if (!/^[A-Za-z_]\w*/.test(rest)) diags.push(makeDiag(d, '« #undef » : nom de macro attendu'));
                break;
            }
            case 'if':
                ifStack.push({ tok: d, seenElse: false });
                break;
            case 'ifdef':
            case 'ifndef':
                if (!/^[A-Za-z_]\w*/.test(rest)) diags.push(makeDiag(d, `« #${name} » : nom de macro attendu`));
                ifStack.push({ tok: d, seenElse: false });
                break;
            case 'elif': {
                if (ifStack.length === 0) diags.push(makeDiag(d, '« #elif » sans « #if »'));
                else if (ifStack[ifStack.length - 1].seenElse) diags.push(makeDiag(d, '« #elif » après « #else »'));
                break;
            }
            case 'else': {
                if (ifStack.length === 0) diags.push(makeDiag(d, '« #else » sans « #if »'));
                else if (ifStack[ifStack.length - 1].seenElse) diags.push(makeDiag(d, '« #else » en double'));
                else ifStack[ifStack.length - 1].seenElse = true;
                break;
            }
            case 'endif':
                if (ifStack.length === 0) diags.push(makeDiag(d, '« #endif » sans « #if »'));
                else ifStack.pop();
                break;
            case 'include': {
                const im = d.text.match(/^#\s*include\s*(?:"([^"]+)"|<([^>]+)>)/);
                if (!im) {
                    diags.push(makeDiag(d, '« #include » : chemin entre guillemets ou chevrons attendu'));
                } else {
                    hasInclude = true;
                    const spec = im[1] ?? im[2];
                    if (options.includeExists && !options.includeExists(spec))
                        diags.push(makeDiag(d, `fichier inclus introuvable : « ${spec} »`));
                }
                break;
            }
            case 'error': {
                const msg = rest.length > 0 ? `directive « #error » : ${rest}` : 'directive « #error »';
                diags.push(makeDiag(d, msg, 'warning'));
                break;
            }
            case 'pragma':
            case 'line':
                break;
            default:
                diags.push(makeDiag(d, `directive de préprocesseur inconnue « #${name} »`));
                break;
        }
    }
    if (!versionTok) {
        if (src.length > 0 || tokens.length > 0 || directives.length > 0)
            diags.push(pointDiag(1, 1, 0, 'directive « #version » absente (recommandé : #version 450)', 'warning'));
    }
    for (const open of ifStack)
        diags.push(makeDiag(open.tok, `« #if » / « #ifdef » sans « #endif » correspondant`));
    void versionLine;

    const n = tokens.length;

    // 2) Délimiteurs (), [], {} : appariement et erreurs.
    const match = new Array<number>(n).fill(-1);
    const openStack: { tok: Tok; idx: number; close: string }[] = [];
    const pairs: Record<string, string> = { '(': ')', '[': ']', '{': '}' };
    const closers = new Set([')', ']', '}']);
    for (let i = 0; i < n; i++) {
        const t = tokens[i];
        if (t.kind !== 'punct') continue;
        if (t.text in pairs) {
            openStack.push({ tok: t, idx: i, close: pairs[t.text] });
        } else if (closers.has(t.text)) {
            const top = openStack.pop();
            if (!top) {
                diags.push(makeDiag(t, `« ${t.text} » fermante sans ouvrante correspondante`));
            } else if (top.close !== t.text) {
                diags.push(makeDiag(t, `« ${t.text} » ne correspond pas à « ${top.tok.text} » (ligne ${top.tok.line})`));
            } else {
                match[top.idx] = i;
                match[i] = top.idx;
            }
        }
    }
    for (const o of openStack)
        diags.push(makeDiag(o.tok, `« ${o.tok.text} » non fermée`));

    // 3) État global collecté au premier passage.
    const structs = new Set<string>();
    const globals = new Map<string, Tok>();
    const functions = new Map<string, FnInfo[]>();
    const definedSignatures = new Set<string>();
    const globalExprRanges: { start: number; end: number; scopes: Map<string, Tok>[] }[] = [];

    interface FnParam { name?: Tok; type: string; }
    interface FnInfo {
        name: string;
        nameTok: Tok;
        returnTok: Tok;
        returnType: string;
        params: FnParam[];
        defined: boolean;
        bodyOpen: number;
        bodyClose: number;
    }

    const knownType = (name: string): boolean =>
        BUILTIN_TYPES.has(name) || structs.has(name) || macros.has(name) || hasInclude;

    const addGlobal = (tok: Tok): void => {
        if (globals.has(tok.text))
            diags.push(makeDiag(tok, `redéclaration globale de « ${tok.text} »`));
        else
            globals.set(tok.text, tok);
    };

    const validateLayout = (openParen: number, closeParen: number): void => {
        // Vérifie grossièrement les qualificatifs de layout : vide ou virgules en trop.
        if (closeParen === openParen + 1) {
            diags.push(makeDiag(tokens[openParen], '« layout() » vide'));
            return;
        }
        let i = openParen + 1;
        while (i < closeParen) {
            if (tokens[i].text === ',') {
                diags.push(makeDiag(tokens[i], 'virgule inattendue dans « layout(...) »'));
                i++;
                continue;
            }
            if (tokens[i].kind !== 'ident') { i++; continue; }
            // Qualificatif : clé [= valeur] ; la valeur peut être une expression jusqu'à la virgule.
            i++;
            if (i < closeParen && tokens[i].text === '=') {
                i++;
                let depth = 0;
                while (i < closeParen) {
                    const t = tokens[i].text;
                    if (t === '(' || t === '[') depth++;
                    else if (t === ')' || t === ']') depth = Math.max(0, depth - 1);
                    else if (t === ',' && depth === 0) break;
                    i++;
                }
            }
            if (i < closeParen && tokens[i].text === ',') i++;
            else if (i < closeParen && tokens[i].text !== ',') {
                // On tolère d'autres mots (row_major, shared, std140...) jusqu'à la virgule.
                while (i < closeParen && tokens[i].text !== ',') i++;
                if (i < closeParen) i++;
            }
        }
    };

    // Ignore les qualificatifs (layout(...), uniform, in, out, const…) et rend l'index du type.
    const skipQualifiers = (start: number, limit: number): number => {
        let i = start;
        while (i < limit) {
            const t = tokens[i];
            if (t.kind !== 'ident') break;
            if (t.text === 'layout' && i + 1 < limit && tokens[i + 1].text === '(') {
                const close = match[i + 1];
                if (close < 0 || close >= limit) return limit;
                validateLayout(i + 1, close);
                i = close + 1;
                continue;
            }
            if (t.text === 'struct') break;
            if (QUALIFIERS.has(t.text)) { i++; continue; }
            break;
        }
        return i;
    };

    const splitTopLevelCommas = (start: number, end: number): [number, number][] => {
        const parts: [number, number][] = [];
        let s = start, i = start;
        while (i < end) {
            const t = tokens[i];
            if (t.text === '(' || t.text === '[' || t.text === '{') {
                const c = match[i];
                if (c >= 0 && c < end) { i = c + 1; continue; }
            }
            if (t.text === ',') {
                parts.push([s, i]);
                s = i + 1;
            }
            i++;
        }
        if (s < end) parts.push([s, end]);
        return parts;
    };

    const findTopLevelSemicolon = (start: number, limit: number): number => {
        let i = start;
        while (i < limit) {
            const t = tokens[i];
            if (t.text === '(' || t.text === '[' || t.text === '{') {
                const c = match[i];
                if (c > i && c < limit) { i = c + 1; continue; }
            }
            if (t.text === ';') return i;
            if (t.text === '}') return -1;
            i++;
        }
        return -1;
    };

    const parseDeclarators = (
        start: number,
        end: number,
        typeName: string,
        onName: (tok: Tok) => void,
        exprRanges: [number, number][],
        allowInitializers: boolean,
    ): void => {
        let i = start;
        if (i >= end) {
            const at = tokens[Math.min(end, n - 1)];
            if (at) diags.push(makeDiag(at, 'déclarateur attendu après le type'));
            return;
        }
        while (i < end) {
            if (tokens[i].kind !== 'ident' || CONTROL_KEYWORDS.has(tokens[i].text) || QUALIFIERS.has(tokens[i].text)) {
                diags.push(makeDiag(tokens[i], 'nom de variable attendu'));
                // Récupération : avance jusqu'à la virgule suivante au niveau 0.
                while (i < end && tokens[i].text !== ',') {
                    if (tokens[i].text === '(' || tokens[i].text === '[' || tokens[i].text === '{') {
                        const c = match[i];
                        if (c > i && c < end) { i = c + 1; continue; }
                    }
                    i++;
                }
                if (i < end && tokens[i].text === ',') i++;
                continue;
            }
            const nameTok = tokens[i];
            onName(nameTok);
            void typeName;
            i++;
            // Tableaux : dimensions
            while (i < end && tokens[i].text === '[') {
                const close = match[i] >= 0 && match[i] < end ? match[i] : end;
                if (close > i + 1) exprRanges.push([i + 1, close]);
                i = Math.min(close + 1, end);
            }
            // Initialiseur
            if (i < end && tokens[i].text === '=') {
                if (!allowInitializers) {
                    diags.push(makeDiag(tokens[i], 'initialisation interdite dans ce contexte'));
                }
                i++;
                const s = i;
                while (i < end && tokens[i].text !== ',') {
                    const t = tokens[i];
                    if (t.text === '(' || t.text === '[' || t.text === '{') {
                        const c = match[i];
                        if (c >= 0 && c < end) { i = c + 1; continue; }
                    }
                    i++;
                }
                if (i > s) exprRanges.push([s, i]);
            }
            if (i < end) {
                if (tokens[i].text === ',') { i++; continue; }
                diags.push(makeDiag(tokens[i], 'virgule ou point-virgule attendu'));
                i = end;
            }
        }
    };

    const validateTypeToken = (tok: Tok): boolean => {
        if (tok.kind !== 'ident') {
            diags.push(makeDiag(tok, 'type attendu'));
            return false;
        }
        if (!knownType(tok.text)) {
            diags.push(makeDiag(tok, `type inconnu « ${tok.text} »`));
            return false;
        }
        return true;
    };

    const isBuiltinVar = (name: string): boolean => {
        if (BUILTIN_VARIABLES.common.has(name)) return true;
        if (stage === 'frag') return BUILTIN_VARIABLES_FRAG.includes(name);
        return BUILTIN_VARIABLES_VERT.includes(name);
    };

    const lookupVar = (name: string, scopes: Map<string, Tok>[]): boolean => {
        for (let s = scopes.length - 1; s >= 0; s--) {
            if (scopes[s].has(name)) return true;
        }
        return globals.has(name);
    };

    const validateExprRange = (start: number, end: number, scopes: Map<string, Tok>[]): void => {
        for (let idx = start; idx < end; idx++) {
            const tok = tokens[idx];
            if (tok.kind !== 'ident') continue;
            const name = tok.text;
            const prev = idx > start ? tokens[idx - 1] : undefined;
            const next = idx + 1 < end ? tokens[idx + 1] : undefined;
            if (prev && prev.text === '.') continue; // champ / composante (swizzle)
            if (name === 'true' || name === 'false') continue;
            if (STATEMENT_KEYWORDS.has(name)) {
                diags.push(makeDiag(tok, `mot-clé « ${name} » inattendu dans une expression (point-virgule manquant ?)`));
                continue;
            }
            if (QUALIFIERS.has(name)) continue;
            if (BUILTIN_TYPES.has(name) || structs.has(name)) {
                const nx = idx + 1 < end ? tokens[idx + 1] : undefined;
                if (nx && nx.kind === 'ident' && !CONTROL_KEYWORDS.has(nx.text) && !QUALIFIERS.has(nx.text)
                    && !STATEMENT_KEYWORDS.has(nx.text)) {
                    diags.push(makeDiag(tok, `déclaration inattendue « ${name} ${nx.text} » (point-virgule manquant ?)`));
                    idx++;
                }
                continue;
            }
            if (macros.has(name)) continue;
            if (isBuiltinVar(name)) continue;
            if (next && next.text === '(') {
                if (BUILTIN_FUNCTIONS.has(name) || functions.has(name)) continue;
                if (hasInclude) continue;
                diags.push(makeDiag(tok, `fonction inconnue « ${name} »`));
                continue;
            }
            if (lookupVar(name, scopes) || hasInclude) continue;
            if (name.startsWith('gl_'))
                diags.push(makeDiag(tok, `variable intégrée inconnue pour cette étape : « ${name} »`));
            else
                diags.push(makeDiag(tok, `identifiant non déclaré « ${name} »`));
        }
        // Deux opérandes accolés sans opérateur : typiquement un point-virgule oublié.
        if (hasInclude) return;
        for (let idx = start; idx + 1 < end; idx++) {
            const a = tokens[idx], b = tokens[idx + 1];
            const bIsWord = b.kind === 'ident' && !STATEMENT_KEYWORDS.has(b.text) && !QUALIFIERS.has(b.text)
                && b.text !== 'true' && b.text !== 'false';
            const aIsWord = a.kind === 'ident' && !STATEMENT_KEYWORDS.has(a.text) && !QUALIFIERS.has(a.text)
                && a.text !== 'true' && a.text !== 'false';
            if (macros.has(a.text) || macros.has(b.text)) continue;
            if (a.kind === 'number' && (b.kind === 'number' || bIsWord || b.text === '(')) {
                diags.push(makeDiag(b, `opérateur ou point-virgule attendu avant « ${b.text} »`));
            } else if (aIsWord && b.kind === 'number' && !BUILTIN_TYPES.has(a.text) && !structs.has(a.text)) {
                diags.push(makeDiag(b, `opérateur ou point-virgule attendu avant « ${b.text} »`));
            } else if (aIsWord && bIsWord && !BUILTIN_TYPES.has(a.text) && !structs.has(a.text)) {
                diags.push(makeDiag(b, `opérateur ou point-virgule attendu avant « ${b.text} »`));
            } else if (a.text === ')' && (b.kind === 'number' || bIsWord || b.text === '(')) {
                diags.push(makeDiag(b, `opérateur ou point-virgule attendu avant « ${b.text} »`));
            } else if (a.text === ']' && (b.kind === 'number' || bIsWord)) {
                diags.push(makeDiag(b, `opérateur ou point-virgule attendu avant « ${b.text} »`));
            }
        }
    };


    const parseFieldDeclarations = (start: number, end: number): { name: Tok; type: string }[] => {
        const fields: { name: Tok; type: string }[] = [];
        let i = start;
        while (i < end) {
            if (tokens[i].text === ';') { i++; continue; }
            if (tokens[i].text === '}') break;
            const stmtStart = i;
            const semi = findTopLevelSemicolon(stmtStart, end);
            const stmtEnd = semi >= 0 ? semi : end;
            if (semi < 0) {
                const last = tokens[Math.max(stmtStart, stmtEnd - 1)];
                if (last) diags.push(makeDiag(last, 'point-virgule manquant dans la déclaration'));
            }
            let j = skipQualifiers(stmtStart, stmtEnd);
            if (j >= stmtEnd) { i = semi >= 0 ? semi + 1 : end; continue; }
            if (tokens[j].kind !== 'ident') {
                diags.push(makeDiag(tokens[j], 'type de champ attendu'));
                i = semi >= 0 ? semi + 1 : end;
                continue;
            }
            const typeTok = tokens[j];
            validateTypeToken(typeTok);
            const ranges: [number, number][] = [];
            parseDeclarators(j + 1, stmtEnd, typeTok.text, (tok) => fields.push({ name: tok, type: typeTok.text }), ranges, true);
            for (const [s, e] of ranges) validateExprRange(s, e, [globals]);
            i = semi >= 0 ? semi + 1 : end;
            if (i === stmtStart) i++;
        }
        return fields;
    };

    const parseFunctionHeader = (j: number, headerEnd: number, defined: boolean, bodyOpen: number, bodyClose: number): FnInfo => {
        const returnTok = tokens[j];
        const nameTok = tokens[j + 1];
        const returnType = returnTok.text;
        if (returnType !== 'void' && !knownType(returnType))
            diags.push(makeDiag(returnTok, `type de retour inconnu « ${returnType} »`));
        const openParen = j + 2;
        if (openParen >= headerEnd || tokens[openParen].text !== '(') {
            diags.push(makeDiag(nameTok, 'parenthèse ouvrante attendue après le nom de fonction'));
        }
        const closeParen = openParen < headerEnd && match[openParen] >= 0 && match[openParen] < headerEnd ? match[openParen] : headerEnd - 1;
        const params: FnParam[] = [];
        const paramNames = new Set<string>();
        const parts = splitTopLevelCommas(Math.min(openParen + 1, closeParen), closeParen);
        if (!(parts.length === 1 && parts[0][1] === parts[0][0] + 1 && tokens[parts[0][0]].text === 'void')) {
            for (const [ps, pe] of parts) {
                let p = ps;
                if (p >= pe) continue;
                if (tokens[p].text === 'void' && pe === p + 1) continue;
                while (p < pe && QUALIFIERS.has(tokens[p].text) && tokens[p].text !== 'layout') p++;
                if (p >= pe) continue;
                const typeTok = tokens[p];
                if (typeTok.kind === 'ident' && !knownType(typeTok.text))
                    diags.push(makeDiag(typeTok, `type de paramètre inconnu « ${typeTok.text} »`));
                let typeName = typeTok.text;
                p++;
                // Tableau dans la déclaration de paramètre ? `float x[3]`
                let paramName: Tok | undefined;
                if (p < pe && tokens[p].kind === 'ident' && !QUALIFIERS.has(tokens[p].text)) {
                    paramName = tokens[p];
                    p++;
                }
                while (p < pe && tokens[p].text === '[') {
                    const c = match[p] >= 0 && match[p] < pe ? match[p] : pe;
                    typeName += '[]';
                    p = Math.min(c + 1, pe);
                }
                if (paramName) {
                    if (paramNames.has(paramName.text))
                        diags.push(makeDiag(paramName, `paramètre « ${paramName.text} » en double`));
                    else paramNames.add(paramName.text);
                }
                params.push({ name: paramName, type: typeName });
            }
        }
        const info: FnInfo = {
            name: nameTok.text,
            nameTok,
            returnTok,
            returnType,
            params,
            defined,
            bodyOpen,
            bodyClose,
        };
        const sigKey = `${nameTok.text}(${params.map(p => p.type).join(',')})`;
        if (defined && definedSignatures.has(sigKey))
            diags.push(makeDiag(nameTok, `redéfinition de la fonction « ${nameTok.text} »`));
        if (defined) definedSignatures.add(sigKey);
        const list = functions.get(nameTok.text) ?? [];
        list.push(info);
        functions.set(nameTok.text, list);
        return info;
    };

    const isFunctionHeader = (j: number, endExclusive: number): boolean => {
        // Forme attendue : <type> <nom> ( ... )   — exactement, sans « = » ni qualificatif.
        if (j + 3 >= endExclusive) return false;
        if (tokens[j].kind !== 'ident' || tokens[j + 1].kind !== 'ident') return false;
        if (CONTROL_KEYWORDS.has(tokens[j].text) || CONTROL_KEYWORDS.has(tokens[j + 1].text)) return false;
        if (tokens[j + 2].text !== '(') return false;
        const close = match[j + 2];
        return close === endExclusive - 1;
    };

    const parseStructDeclaration = (j: number, qualifierStart: number): number => {
        let i = j + 1;
        let structName: string | undefined;
        if (i < n && tokens[i].kind === 'ident' && tokens[i].text !== '{') {
            structName = tokens[i].text;
            structs.add(structName);
            i++;
        }
        if (i >= n || tokens[i].text !== '{') {
            if (i < n) diags.push(makeDiag(tokens[i], '« { » attendue dans une structure'));
            return i < n ? i + 1 : n;
        }
        const close = match[i] >= 0 ? match[i] : n;
        const fields = parseFieldDeclarations(i + 1, Math.min(close, n));
        void fields;
        let after = Math.min(close + 1, n);
        if (after >= n) return n;
        const semi = findTopLevelSemicolon(after, n);
        if (semi < 0) {
            const last = tokens[Math.min(after, n - 1)];
            if (last) diags.push(makeDiag(last, 'point-virgule manquant après la structure'));
            return after;
        }
        if (semi > after) {
            const ranges: [number, number][] = [];
            const typeName = structName ?? 'struct';
            parseDeclarators(after, semi, typeName, addGlobal, ranges, true);
            for (const [s, e] of ranges) globalExprRanges.push({ start: s, end: e, scopes: [globals] });
        }
        void qualifierStart;
        return semi + 1;
    };

    const parseInterfaceBlock = (j: number, headerEnd: number, bodyOpen: number, qualifierStart: number): number => {
        const blockNameTok = tokens[j];
        const blockName = blockNameTok.text;
        void headerEnd;
        structs.add(blockName);
        const close = match[bodyOpen] >= 0 ? match[bodyOpen] : n;
        const fields = parseFieldDeclarations(bodyOpen + 1, Math.min(close, n));
        let i = Math.min(close + 1, n);
        if (i < n && tokens[i].text === ';') {
            // Bloc sans nom d'instance : ses champs sont accessibles directement.
            for (const f of fields) addGlobal(f.name);
            return i + 1;
        }
        // Bloc avec nom d'instance : `uniform Bloc { ... } instance;`
        const semi = findTopLevelSemicolon(i, n);
        if (semi < 0) {
            const last = tokens[Math.max(i, Math.min(n - 1, i))];
            if (last) diags.push(makeDiag(last, 'point-virgule manquant après le bloc d’interface'));
            return i;
        }
        const ranges: [number, number][] = [];
        parseDeclarators(i, semi, blockName, addGlobal, ranges, true);
        for (const [s, e] of ranges) globalExprRanges.push({ start: s, end: e, scopes: [globals] });
        return semi + 1;
    };

    const parseTopLevelDeclaration = (j: number, end: number): void => {
        if (j >= end) return;
        const typeTok = tokens[j];
        if (typeTok.kind !== 'ident') {
            diags.push(makeDiag(typeTok, 'type ou nom de bloc attendu'));
            return;
        }
        validateTypeToken(typeTok);
        const ranges: [number, number][] = [];
        parseDeclarators(j + 1, end, typeTok.text, addGlobal, ranges, true);
        for (const [s, e] of ranges) globalExprRanges.push({ start: s, end: e, scopes: [globals] });
    };

    // ── Premier passage : niveau supérieur ────────────────────────────────
    let i = 0;
    while (i < n) {
        const t = tokens[i];
        if (t.text === ';') { i++; continue; }
        if (t.text === '}') { i++; continue; }
        if (t.text === 'precision') {
            const semi = findTopLevelSemicolon(i, n);
            if (semi < 0) { diags.push(makeDiag(t, 'point-virgule manquant après « precision »')); break; }
            let p = i + 1;
            while (p < semi && QUALIFIERS.has(tokens[p].text)) p++;
            if (p >= semi) diags.push(makeDiag(t, 'type attendu après « precision »'));
            else validateTypeToken(tokens[p]);
            i = semi + 1;
            continue;
        }
        const start = i;
        const j = skipQualifiers(start, n);
        if (j >= n) {
            const last = tokens[n - 1];
            if (last) diags.push(makeDiag(last, 'déclaration incomplète'));
            break;
        }
        if (tokens[j].text === 'struct') {
            i = parseStructDeclaration(j, start);
            if (i <= start) i = start + 1;
            continue;
        }
        // Cherche le prochain ';', '{' ou '}' au niveau 0 (hors parenthèses/crochets).
        let k = j, pd = 0, bd = 0;
        while (k < n) {
            const tk = tokens[k].text;
            if (tk === '(') pd++;
            else if (tk === ')') pd = Math.max(0, pd - 1);
            else if (tk === '[') bd++;
            else if (tk === ']') bd = Math.max(0, bd - 1);
            else if (pd === 0 && bd === 0 && (tk === ';' || tk === '{' || tk === '}')) break;
            k++;
        }
        if (k >= n) {
            const last = tokens[n - 1];
            if (last) diags.push(makeDiag(last, 'point-virgule manquant'));
            break;
        }
        const term = tokens[k].text;
        if (term === '}') {
            const last = tokens[Math.max(start, k - 1)];
            diags.push(makeDiag(last, 'point-virgule manquant avant « } »'));
            i = k + 1;
            continue;
        }
        if (term === ';') {
            if (isFunctionHeader(j, k)) {
                parseFunctionHeader(j, k, false, -1, -1);
            } else {
                parseTopLevelDeclaration(j, k);
            }
            i = k + 1;
            continue;
        }
        // term === '{'
        if (isFunctionHeader(j, k)) {
            const close = match[k] >= 0 ? match[k] : n;
            parseFunctionHeader(j, k, true, k, close);
            i = close + 1;
            continue;
        }
        // Bloc d'interface (uniform/buffer/in/out Bloc { ... };) ?
        const qualWords = new Set<string>();
        for (let q = start; q < j; q++) if (tokens[q].kind === 'ident') qualWords.add(tokens[q].text);
        const interfaceQual = ['uniform', 'buffer', 'in', 'out', 'shared'].some(q => qualWords.has(q));
        if (interfaceQual && tokens[j].kind === 'ident' && k === j + 1) {
            i = parseInterfaceBlock(j, k, k, start);
            if (i <= start) i = start + 1;
            continue;
        }
        // Point-virgule oublié avant une fonction : `uniform vec4 x void main() { ... }`.
        let fnStart = -1;
        for (let s = j + 1; s < k; s++) {
            if (isFunctionHeader(s, k)) { fnStart = s; break; }
        }
        if (fnStart >= 0) {
            const prev = tokens[fnStart - 1];
            const fnName = tokens[fnStart + 1]?.text ?? '?';
            diags.push(makeDiag(prev, `point-virgule manquant avant la fonction « ${fnName} »`));
            if (fnStart > j) parseTopLevelDeclaration(j, fnStart);
            const closeFn = match[k] >= 0 ? match[k] : n;
            parseFunctionHeader(fnStart, k, true, k, closeFn);
            i = closeFn + 1;
            continue;
        }
        // Initialisation agrégée au niveau global : `float a[2] = { ... };`
        const close = match[k] >= 0 ? match[k] : k;
        const semi = findTopLevelSemicolon(Math.min(close + 1, n), n);
        if (semi < 0) {
            const last = tokens[Math.max(j, Math.min(n - 1, close))];
            if (last) diags.push(makeDiag(last, 'point-virgule manquant'));
            i = Math.min(close + 1, n);
            if (i <= start) i = start + 1;
            continue;
        }
        parseTopLevelDeclaration(j, semi);
        i = semi + 1;
    }

    // ── Validation des expressions et des blocs ───────────────────────────

    for (const r of globalExprRanges) validateExprRange(r.start, r.end, r.scopes);

    // Parser de déclarations locales : `start..end` sans point-virgule.
    const parseLocalDeclarationRange = (start: number, end: number, scopes: Map<string, Tok>[]): void => {
        if (start >= end) return;
        let j = start;
        while (j < end && QUALIFIERS.has(tokens[j].text)) {
            if (tokens[j].text === 'layout' && j + 1 < end && tokens[j + 1].text === '(') {
                const c = match[j + 1];
                if (c < 0 || c >= end) { j = end; break; }
                validateLayout(j + 1, c);
                j = c + 1;
                continue;
            }
            j++;
        }
        if (j >= end) return;
        const typeTok = tokens[j];
        if (typeTok.text === 'struct') {
            // Structure locale : rare ; on ne pousse pas plus loin.
            return;
        }
        validateTypeToken(typeTok);
        const scope = scopes[scopes.length - 1];
        const ranges: [number, number][] = [];
        parseDeclarators(j + 1, end, typeTok.text, (tok) => {
            if (scope.has(tok.text))
                diags.push(makeDiag(tok, `redéclaration de « ${tok.text} » dans cette portée`));
            else
                scope.set(tok.text, tok);
        }, ranges, true);
        for (const [s, e] of ranges) validateExprRange(s, e, scopes);
    };

    const isLocalDeclarationStart = (start: number, limit: number): boolean => {
        let j = start;
        while (j < limit && QUALIFIERS.has(tokens[j].text)) {
            if (tokens[j].text === 'layout' && j + 1 < limit && tokens[j + 1].text === '(') {
                const c = match[j + 1];
                if (c < 0 || c >= limit) return false;
                j = c + 1;
                continue;
            }
            j++;
        }
        if (j >= limit) return false;
        const t = tokens[j];
        if (t.kind !== 'ident') return false;
        if (CONTROL_KEYWORDS.has(t.text) || QUALIFIERS.has(t.text)) return false;
        const nx = tokens[j + 1];
        if (!nx || j + 1 >= limit) return false;
        return nx.kind === 'ident' && !CONTROL_KEYWORDS.has(nx.text) && !QUALIFIERS.has(nx.text);
    };

    const parseBlockRange = (
        start: number,
        end: number,
        scopes: Map<string, Tok>[],
        loopDepth: number,
        switchDepth: number,
        fn: FnInfo,
    ): void => {
        let idx = start;
        while (idx < end) {
            const before = idx;
            idx = parseStatement(idx, end, scopes, loopDepth, switchDepth, fn);
            if (idx <= before) idx = before + 1;
            if (idx > end) break;
        }
    };

    const findSemicolonOrBlockEnd = (start: number, limit: number): number => {
        let i = start;
        while (i < limit) {
            const t = tokens[i];
            if (t.text === '(' || t.text === '[' || t.text === '{') {
                const c = match[i];
                if (c > i && c < limit) { i = c + 1; continue; }
            }
            if (t.text === ';') return i;
            if (t.text === '}') return -1;
            i++;
        }
        return -1;
    };

    const expectSemicolon = (i: number, limit: number, message = 'point-virgule manquant'): number => {
        if (i < limit && tokens[i].text === ';') return i + 1;
        const at = tokens[Math.max(0, Math.min(i - 1, n - 1))];
        if (at) diags.push(makeDiag(at, message));
        // Avance jusqu'au prochain ; ou la fin du bloc.
        let j = i;
        while (j < limit && tokens[j].text !== ';' && tokens[j].text !== '}') j++;
        return j < limit && tokens[j].text === ';' ? j + 1 : j;
    };

    function parseStatement(
        i: number,
        limit: number,
        scopes: Map<string, Tok>[],
        loopDepth: number,
        switchDepth: number,
        fn: FnInfo,
    ): number {
        if (i >= limit) return limit;
        const tok = tokens[i];
        const txt = tok.text;

        // Bloc `{ ... }`
        if (txt === '{') {
            const close = match[i] >= 0 && match[i] <= limit ? match[i] : limit;
            scopes.push(new Map());
            parseBlockRange(i + 1, close, scopes, loopDepth, switchDepth, fn);
            scopes.pop();
            return close + 1;
        }
        if (txt === ';') return i + 1;

        // if / else
        if (txt === 'if') {
            let p = i + 1;
            if (p < limit && tokens[p].text === '(') {
                const close = match[p] >= 0 && match[p] < limit ? match[p] : p;
                validateExprRange(p + 1, close, scopes);
                p = close + 1;
            } else if (p < limit) {
                diags.push(makeDiag(tokens[p], '« ( » attendue après « if »'));
            }
            p = parseStatement(p, limit, scopes, loopDepth, switchDepth, fn);
            if (p < limit && tokens[p].text === 'else') {
                p = parseStatement(p + 1, limit, scopes, loopDepth, switchDepth, fn);
            }
            return p;
        }

        // for (init ; cond ; inc) corps
        if (txt === 'for') {
            let p = i + 1;
            if (p >= limit || tokens[p].text !== '(') {
                if (p < limit) diags.push(makeDiag(tokens[p], '« ( » attendue après « for »'));
                return p < limit ? p + 1 : limit;
            }
            const open = p;
            const close = match[open] >= 0 && match[open] < limit ? match[open] : limit;
            const loopScope = new Map<string, Tok>();
            scopes.push(loopScope);
            // Sépare les trois clauses aux points-virgules de niveau 0.
            const clauses: [number, number][] = [];
            let cs = open + 1, q = open + 1;
            while (q < close) {
                const t = tokens[q];
                if (t.text === '(' || t.text === '[' || t.text === '{') {
                    const c = match[q];
                    if (c > q && c < close) { q = c + 1; continue; }
                }
                if (t.text === ';' && clauses.length < 2) { clauses.push([cs, q]); cs = q + 1; }
                q++;
            }
            clauses.push([cs, close]);
            if (clauses.length !== 3)
                diags.push(makeDiag(tok, 'en-tête de « for » mal formé (attendu : init ; condition ; incrément)'));
            const [initS, initE] = clauses[0];
            const [condS, condE] = clauses[1] ?? [close, close];
            const [incS, incE] = clauses[2] ?? [close, close];
            if (initS < initE) {
                if (isLocalDeclarationStart(initS, initE)) parseLocalDeclarationRange(initS, initE, scopes);
                else validateExprRange(initS, initE, scopes);
            }
            validateExprRange(condS, condE, scopes);
            validateExprRange(incS, incE, scopes);
            p = parseStatement(close + 1, limit, scopes, loopDepth + 1, switchDepth, fn);
            scopes.pop();
            return p;
        }

        if (txt === 'while') {
            let p = i + 1;
            if (p < limit && tokens[p].text === '(') {
                const close = match[p] >= 0 && match[p] < limit ? match[p] : p;
                validateExprRange(p + 1, close, scopes);
                p = close + 1;
            } else if (p < limit) {
                diags.push(makeDiag(tokens[p], '« ( » attendue après « while »'));
            }
            return parseStatement(p, limit, scopes, loopDepth + 1, switchDepth, fn);
        }

        if (txt === 'do') {
            let p = parseStatement(i + 1, limit, scopes, loopDepth + 1, switchDepth, fn);
            if (p < limit && tokens[p].text === 'while') {
                p++;
                if (p < limit && tokens[p].text === '(') {
                    const close = match[p] >= 0 && match[p] < limit ? match[p] : p;
                    validateExprRange(p + 1, close, scopes);
                    p = close + 1;
                } else if (p < limit) {
                    diags.push(makeDiag(tokens[p], '« ( » attendue après « while »'));
                }
                p = expectSemicolon(p, limit, 'point-virgule manquant après « do { … } while (…) »');
            } else if (p < limit || true) {
                diags.push(makeDiag(tok, '« while » attendu pour fermer « do »'));
            }
            return p;
        }

        if (txt === 'switch') {
            let p = i + 1;
            if (p < limit && tokens[p].text === '(') {
                const close = match[p] >= 0 && match[p] < limit ? match[p] : p;
                validateExprRange(p + 1, close, scopes);
                p = close + 1;
            } else if (p < limit) {
                diags.push(makeDiag(tokens[p], '« ( » attendue après « switch »'));
            }
            if (p < limit && tokens[p].text === '{') {
                const close = match[p] >= 0 && match[p] <= limit ? match[p] : limit;
                scopes.push(new Map());
                let q = p + 1;
                while (q < close) {
                    const tb = q;
                    const t = tokens[q].text;
                    if (t === 'case') {
                        const colon = findColon(q + 1, close);
                        if (colon < 0) { diags.push(makeDiag(tokens[q], '« : » attendu après « case »')); q = close; break; }
                        validateExprRange(q + 1, colon, scopes);
                        q = colon + 1;
                    } else if (t === 'default') {
                        if (q + 1 < close && tokens[q + 1].text === ':') q += 2;
                        else { diags.push(makeDiag(tokens[q], '« : » attendu après « default »')); q++; }
                    } else {
                        q = parseStatement(q, close, scopes, loopDepth, switchDepth + 1, fn);
                    }
                    if (q <= tb) q = tb + 1;
                }
                scopes.pop();
                return close + 1;
            }
            return p;
        }

        if (txt === 'case' || txt === 'default') {
            diags.push(makeDiag(tok, `« ${txt} » en dehors d'un « switch »`));
            return i + 1;
        }

        if (txt === 'else') {
            diags.push(makeDiag(tok, '« else » sans « if »'));
            return parseStatement(i + 1, limit, scopes, loopDepth, switchDepth, fn);
        }

        if (txt === 'return') {
            const semi = findSemicolonOrBlockEnd(i + 1, limit);
            const end = semi >= 0 ? semi : limit;
            const hasValue = end > i + 1;
            if (fn.returnType !== 'void' && !hasValue && !hasInclude)
                diags.push(makeDiag(tok, `valeur de retour attendue (type « ${fn.returnType} »)`));
            if (fn.returnType === 'void' && hasValue && !hasInclude)
                diags.push(makeDiag(tokens[i + 1], 'une fonction « void » ne retourne pas de valeur'));
            if (hasValue) validateExprRange(i + 1, end, scopes);
            if (semi < 0) {
                const last = tokens[Math.max(i, end - 1)];
                diags.push(makeDiag(last, 'point-virgule manquant après « return »'));
                return end;
            }
            return semi + 1;
        }

        if (txt === 'break' || txt === 'continue') {
            if (loopDepth === 0 && switchDepth === 0)
                diags.push(makeDiag(tok, `« ${txt} » en dehors d'une boucle ou d'un « switch »`));
            return expectSemicolon(i + 1, limit, `point-virgule manquant après « ${txt} »`);
        }

        if (txt === 'discard') {
            if (stage !== 'frag')
                diags.push(makeDiag(tok, '« discard » n’est autorisé que dans un shader de fragment'));
            return expectSemicolon(i + 1, limit, 'point-virgule manquant après « discard »');
        }

        // Déclaration locale
        if (isLocalDeclarationStart(i, limit)) {
            const semi = findSemicolonOrBlockEnd(i, limit);
            const end = semi >= 0 ? semi : limit;
            parseLocalDeclarationRange(i, end, scopes);
            if (semi < 0) {
                const last = tokens[Math.max(i, end - 1)];
                diags.push(makeDiag(last, 'point-virgule manquant après la déclaration'));
                return end;
            }
            return semi + 1;
        }

        // Expression (instruction)
        const semi = findSemicolonOrBlockEnd(i, limit);
        const end = semi >= 0 ? semi : limit;
        validateExprRange(i, end, scopes);
        if (semi < 0) {
            const last = tokens[Math.max(i, end - 1)];
            diags.push(makeDiag(last, 'point-virgule manquant en fin d’instruction'));
            return end;
        }
        return semi + 1;
    }

    function findColon(start: number, limit: number): number {
        let i = start;
        while (i < limit) {
            const t = tokens[i];
            if (t.text === '(' || t.text === '[' || t.text === '{') {
                const c = match[i];
                if (c > i && c < limit) { i = c + 1; continue; }
            }
            if (t.text === ':') return i;
            if (t.text === ';' || t.text === '}') return -1;
            i++;
        }
        return -1;
    }

    // 4) Corps des fonctions : portée des paramètres, déclarations, expressions.
    const allFns: FnInfo[] = [];
    for (const list of functions.values()) for (const f of list) allFns.push(f);
    for (const fn of allFns) {
        if (!fn.defined) continue;
        if (fn.bodyOpen < 0 || fn.bodyOpen >= n) continue;
        const close = fn.bodyClose >= 0 && fn.bodyClose <= n ? fn.bodyClose : n;
        const fnScope = new Map<string, Tok>();
        for (const p of fn.params) if (p.name) fnScope.set(p.name.text, p.name);
        const scopes: Map<string, Tok>[] = [fnScope];
        parseBlockRange(Math.min(fn.bodyOpen + 1, close), close, scopes, 0, 0, fn);
    }

    // 5) Point d'entrée `main`.
    const mains = (functions.get('main') ?? []).filter(f => f.defined);
    if (mains.length === 0) {
        if (tokens.length > 0)
            diags.push(makeDiag(tokens[0], 'fonction « main » manquante'));
        else if (directives.length === 0)
            diags.push(pointDiag(1, 1, 0, 'fonction « main » manquante'));
        else
            diags.push(makeDiag(directives[0], 'fonction « main » manquante'));
    } else {
        for (const main of mains) {
            if (main.returnType !== 'void')
                diags.push(makeDiag(main.returnTok, '« main » doit renvoyer void'));
            if (main.params.length > 0)
                diags.push(makeDiag(main.nameTok, '« main » ne doit pas prendre de paramètre'));
        }
    }

    // Trie par position pour des diagnostics stables.
    diags.sort((a, b) => a.line - b.line || a.col - b.col || a.message.localeCompare(b.message));
    return diags;
}
