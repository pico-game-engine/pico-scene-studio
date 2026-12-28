"""Button-only walkthrough shared by the reference and blank-project tests."""
import king

names = 'up down right left enter esc i h s l idle m tick'.split()


class Route:
    def __init__(self, game):
        self.game = game
        self.path = []

    def press(self, key, times=1):
        for _ in range(times):
            self.path.append(key)
            self.game.key(key)

    def advance(self):
        while self.game.pages:
            self.press(king.OK)

    def walk(self, spot):
        assert not self.game.menu and not self.game.pages
        target = next(s for s in self.game.place["spots"] if s["name"] == spot)
        delta = target["x"] - self.game.x
        self.press(king.RIGHT if delta > 0 else king.LEFT, round(abs(delta)/5))
        assert self.game.target() == target

    def choose(self, action):
        assert action in self.game.menu, (action, self.game.menu, self.game.view(), self.game.flags)
        self.press(king.RIGHT if self.game.mode == "bag" else king.DOWN, self.game.menu.index(action))
        self.press(king.OK)

    def do(self, spot, action=None):
        self.walk(spot)
        if action and action.startswith('*'):
            self.press(king.BAG)
            self.choose(action[1:])
        else:
            self.press(king.OK)
            if action:
                self.choose(action)
        self.advance()

    def play(self, final):
        self.press(king.OK)
        assert self.game.intro
        self.advance()
        self.press(king.HINT)
        first = self.game.pages[0]
        self.advance()
        self.press(king.HINT)
        assert self.game.pages[0] != first
        self.advance()
        self.do("Candles", "Take some wax")
        self.do("Golden griffin", "Pull its beak")
        self.do("Wizard's tower")
        self.do("Writing desk", "Read the handover")
        self.do("Writing desk", "Take an ink bottle")
        self.do("Writing desk", "Search the drawers")
        self.do("Enchanted mirror", "*Holiday ticket")
        self.do("Three green bottles", "Test the middle bottle")
        self.do("Throne Room")
        self.do("King Reginald", "*Sleeping draught")
        self.do("Dr Mortis", "Examine the patient")
        self.do("Courtyard")
        for _ in range(4):
            self.do("Barrel", "Examine")
        self.do("Sir Render", "*Coin")
        self.do("Keith", "Bow")
        self.do("Keith", "Kiss the royal foot")
        self.do("Death Office")
        self.do("Bell", "Ring twice")
        self.do("Nigel", "*Death certificate")
        self.do("Courtyard")
        self.do("Kitchen")
        self.do("Sausages", "Take a link")
        self.do("Chopping block", "*Wax")
        self.do("Bernard", "*Lozenge")
        self.do("Courtyard")
        self.do("Royal garden")
        self.do("Royal dog", "*Sausage")
        self.do("Onions", "Pull up an onion")
        self.do("Onions", "Try the gold bulb")
        self.do("Courtyard")
        self.do("Throne Room")
        self.do("King Reginald", "*Hand")
        self.do("Courtyard")
        self.do("Sir Render", "*Warrant")
        self.do("Sword in the stone", "Pull the sword")
        self.do("Sword in the stone", "Take the stone")
        self.do("Roped crate", "*Sword and stone")
        self.do("Courtyard")
        self.do("Kitchen")
        self.do("Chopping block", "*Empty kit")
        self.do("Courtyard")
        self.do("Throne Room")
        self.do("King Reginald", "*Restoration kit")
        self.do("King Reginald", "Show evidence against the wizard")
        assert self.game.room == 7
        self.walk("Keith" if final == "bird" else "King Reginald")
        self.press(king.BAG)
        self.choose(dict(bird="Gold feather", bones="Trousers", human="Restoration kit")[final])
        while not self.game.title:
            assert self.game.pages
            self.press(king.OK)
        assert final in self.game.flags and "trial" in self.game.flags
        assert "complaints" in self.game.pages[-2]
        return [names[k] for k in self.path]
