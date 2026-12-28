import type { Look } from '../look/look';

/** Colours of the pool of light, from its middle outwards. The edge is the page colour, fully clear. */
export interface Pool {
  centre: string;
  middle: string;
  edge: string;
}

/** Light and floor for each page look. */
export interface Lighting {
  spot: number;
  ambient: number;
  environment: number;
  /** opacity of the unit's shadow on the floor */
  shadow: number;
  /** warm pool of light under the unit */
  pool: Pool;
  lcdGlow: number;
  /** emissive level of a lit pad between beats */
  padGlow: number;
}

export const LIGHTING: Record<Look, Lighting> = {
  light: {
    spot: 300, ambient: 0.45, environment: 0.45, shadow: 0.22, lcdGlow: 0.35, padGlow: 0.15,
    pool: { centre: 'rgba(255,184,112,.62)', middle: 'rgba(255,206,152,.36)', edge: 'rgba(236,235,231,0)' },
  },
  dark: {
    spot: 420, ambient: 0.05, environment: 0.25, shadow: 0.55, lcdGlow: 0.9, padGlow: 0.4,
    pool: { centre: 'rgba(74,52,36,.95)', middle: 'rgba(52,37,27,.6)', edge: 'rgba(18,19,21,0)' },
  },
};
