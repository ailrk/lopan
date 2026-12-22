import { twice } from './u';
export function area(n: number): number { return twice(n) + inner(n) + secret(n) + dup(n); }
export function shadow(twice: number): number { return twice + 1; }
