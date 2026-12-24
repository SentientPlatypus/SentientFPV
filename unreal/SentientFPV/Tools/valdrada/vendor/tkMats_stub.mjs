// stand-ins for Valdrada's tower-kit materials: the exporter only needs to know what each surface is
let id = 0;
const mat = (o) => ({ ...o, uuid: 'm' + id++, userData: {} });
const cache = new Map();
const get = (k, o) => cache.get(k) || cache.set(k, mat(o)).get(k);
export const surfMat = (set, tint) => get('s|' + set + '|' + tint, { kind: 'surf', set, tint: tint || null });
export const partMat = (set, tint) => get('p|' + set + '|' + tint, { kind: 'part', set, tint: tint || null });
export const cwGlassMat = (fam) => get('g|' + JSON.stringify(fam), { kind: 'glass', fam: fam && fam.alb ? fam : null });
export const winGlassMat = () => get('win', { kind: 'win' });
export const litWinMat = () => get('lit', { kind: 'lit' });
export const tkFacadeMat = () => get('fac', { kind: 'fac' });
export const holdNight = () => {};
export const tkMatsReady = Promise.resolve();
