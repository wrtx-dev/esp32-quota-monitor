-- Admin backend settings table.
-- admin_pw stores the PBKDF2-SHA256 hash of the admin password:
--   pbkdf2$<iterations>$<salt hex>$<derived key hex>
-- admin_initial = '1' forces the admin to set a new password on first login.
-- admin_epoch is rotated on password change / logout to invalidate old cookies.
--
-- No password hash is committed here: on a fresh database the admin page offers
-- a first-run setup (POST /api/admin/setup) to choose the admin password.
CREATE TABLE IF NOT EXISTS admin_settings (
  key TEXT PRIMARY KEY,
  value TEXT NOT NULL
);
