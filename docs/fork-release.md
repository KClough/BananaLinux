A test build from KClough's fork for the RG DS Plus: BananaOS 0.8.2-rc2 with Ask and the accent colour in games' menus, PokeDaisy 1.7.2 in the Store and the fix for games that started without sound. It isn't an official BananaOS release, and 0.8.2-rc2 is itself a test version. Not tried on a handheld before it was published.

On top of BananaOS's [0.8.2-rc2 branch](https://github.com/Bananalinux/BananaLinux/tree/fix/0.8.2-rc2):

- **Ask** on the game panel: Bananalinux/BananaLinux#540
- **Ask** in BananaDS's menu: Bananalinux/SuperDrastic#63
- **The accent colour** in BananaDS's and BananaFront's menus and volume pill: Bananalinux/SuperDrastic#41, Bananalinux/BananaFront#5
- **PokeDaisy 1.7.2** in the Store, its games on the second card, and the wait for the menu's sound to close before a game starts: Bananalinux/BananaLinux#639

To get these builds over Wi-Fi, put `update_repo = KClough/BananaLinux` in `banana/settings.conf` (BananaOS 0.8.0 or later), then use Settings › System › Updates. Take the line out to go back to BananaOS's own.

An update doesn't change the card's partition table: 0.8.1's [notes on #582](https://github.com/Bananalinux/BananaLinux/releases/tag/v0.8.1) still apply to a card made from an older image.

Built and started in QEMU by this repository's GitHub Actions.
