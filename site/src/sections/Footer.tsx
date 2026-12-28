import styles from './content.module.css';
import { REPO_URL } from './links';
import { VIDEO_URL } from './Video';

export function Footer() {
  return (
    <footer className={styles.footer}>
      <div className="wrap">
        <span>Sinter, made by Ani.</span>
        <div className={styles.footerLinks}>
          <a href={VIDEO_URL} target="_blank" rel="noopener">Demo video on YouTube</a>
          <a href={REPO_URL} target="_blank" rel="noopener">Source code on GitHub</a>
        </div>
      </div>
    </footer>
  );
}
