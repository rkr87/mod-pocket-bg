-- mod-pocket-bg: bring an existing mod_pocket_bg table up to the current
-- schema. Run this once against your CHARACTERS database.
--
-- Only needed if the table was created by a build before owner_guid existed.
-- A fresh install does not need it: the module creates the correct table itself.
--
-- Some armoured setups run the server as a user without ALTER rights, which is
-- why this is here as a manual step.

USE `acore_characters`;

ALTER TABLE `mod_pocket_bg`
    ADD COLUMN `owner_guid` INT UNSIGNED NULL DEFAULT NULL;

-- Bots armed before ownership was tracked cannot be attributed to anyone.
-- Clear them; they need .pocket on again. (The module does this on startup too.)
DELETE FROM `mod_pocket_bg` WHERE `owner_guid` IS NULL;
