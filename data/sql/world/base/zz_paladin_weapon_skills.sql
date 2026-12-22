-- Blood elf paladins start with swords instead of maces, as before patch 3.3.
-- Kept out of player_starting_weapon_skills.sql: a change there makes the updater run it again, and it
-- deletes the rows other modules add for their own races and combinations.
SET @SWORDS := 43, @MACES := 54, @2HMACES := 160;
SET @BLOOD_ELF := 512, @PALADIN := 2;
SET @ALL_BUT_BLOOD_ELF := 4294966783;

DELETE FROM `playercreateinfo_skills` WHERE `classMask` = @PALADIN AND `raceMask` IN (0, @ALL_BUT_BLOOD_ELF) AND `skill` IN (@MACES, @2HMACES);
DELETE FROM `playercreateinfo_skills` WHERE `classMask` = @PALADIN AND `raceMask` = @BLOOD_ELF AND `skill` = @SWORDS;
INSERT INTO `playercreateinfo_skills` (`raceMask`, `classMask`, `skill`, `rank`, `comment`) VALUES
(@ALL_BUT_BLOOD_ELF, @PALADIN, @MACES, 0, 'Paladin - Maces'),
(@ALL_BUT_BLOOD_ELF, @PALADIN, @2HMACES, 0, 'Paladin - Two-Handed Maces'),
(@BLOOD_ELF, @PALADIN, @SWORDS, 0, 'Paladin - Swords');
