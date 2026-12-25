import unittest

import ghostwarp


class Contract(unittest.TestCase):
    def test_device(self):
        self.assertTrue(ghostwarp.device_name().startswith("ghostwarp "))

    def test_passes(self):
        self.assertIn("lift", ghostwarp.pass_names())


if __name__ == "__main__":
    unittest.main()
