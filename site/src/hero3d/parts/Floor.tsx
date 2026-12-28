import { useEffect, useMemo } from 'react';
import { useScene } from '../scene';
import { canvasTexture, seededRandom } from '../textures';
import { D, FLOOR, W } from '../units';
import { Flat } from './shapes';

/** The unit's shadow on the page and a warm pool of light. Lives outside the tilting unit. */
export function Floor() {
  const { lighting } = useScene();
  const { centre, middle, edge } = lighting.pool;
  const pool = useMemo(() => canvasTexture(1024, 1024, (g, w, h) => {
    const glow = g.createRadialGradient(w / 2, h / 2, 0, w / 2, h / 2, w / 2);
    glow.addColorStop(0, centre);
    glow.addColorStop(0.45, middle);
    glow.addColorStop(1, edge);
    g.fillStyle = glow;
    g.fillRect(0, 0, w, h);
    // fine noise so the soft gradient does not band into rings; clear pixels stay clear,
    // or they would show as grey specks on the light page
    const random = seededRandom(11);
    const image = g.getImageData(0, 0, w, h);
    for (let i = 3; i < image.data.length; i += 4) {
      const noise = (random() - 0.5) * 6;
      if (image.data[i] > 0) image.data[i] = Math.max(0, image.data[i] + noise);
    }
    g.putImageData(image, 0, 0);
  }), [centre, middle, edge]);
  useEffect(() => () => pool.dispose(), [pool]);

  return (
    <>
      <Flat size={[18, 18]} position={[-0.6, FLOOR - 0.001, 0.4]} renderOrder={0}>
        <meshBasicMaterial map={pool} transparent depthWrite={false} toneMapped={false} />
      </Flat>
      <Flat size={[60, 60]} position={[0, FLOOR, 0]} renderOrder={1}>
        <shadowMaterial opacity={lighting.shadow} />
      </Flat>
    </>
  );
}

/** Soft contact shadow right under the unit; moves with it. */
export function ContactShadow() {
  const texture = useMemo(() => canvasTexture(512, 360, (g, w, h) => {
    g.filter = 'blur(22px)';
    g.fillStyle = 'rgba(0,0,0,.5)';
    g.fillRect(46, 46, w - 92, h - 92);
  }), []);
  return (
    <Flat size={[W + 1.6, D + 1.4]} position={[0, FLOOR + 0.001, 0]} renderOrder={2}>
      <meshBasicMaterial map={texture} transparent depthWrite={false} />
    </Flat>
  );
}
