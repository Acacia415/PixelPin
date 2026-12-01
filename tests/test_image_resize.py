"""User size/unit/lock sequences, including quantization and distorted inputs."""
import unittest
from core.image_resize import ImageResizeState


class ImageResizeTests(unittest.TestCase):
    def test_lock_captures_current_pixel_ratio_instead_of_resetting_to_source(self):
        state=ImageResizeState(400,200)
        state.set_width(200);state.set_height(150);state.set_locked(True)
        state.set_width(320);self.assertEqual(state.pixel_size(),(320,240))
        state.set_height(180);self.assertEqual(state.pixel_size(),(240,180))
        state.set_locked(False);state.set_height(200)
        state.set_locked(True);state.set_width(300);self.assertEqual(state.pixel_size(),(300,250))

    def test_unit_switch_preserves_size_through_integer_percent_quantization(self):
        state=ImageResizeState(333,201)
        state.set_width(100);state.set_height(100);state.set_percent(True)
        self.assertEqual((state.width,state.height),(30,50))
        self.assertEqual(state.pixel_size(),(100,101))
        state.set_percent(False);self.assertEqual(state.pixel_size(),(100,101))
        state.set_percent(False);self.assertEqual(state.pixel_size(),(100,101))

    def test_percent_lock_links_percentages_and_restore_sets_hundred_without_changing_lock(self):
        state=ImageResizeState(400,200)
        state.set_percent(True);state.set_width(50);state.set_height(75);state.set_locked(True)
        state.set_width(80);self.assertEqual((state.width,state.height),(80,80))
        self.assertEqual(state.pixel_size(),(320,160))
        state.restore_original();self.assertTrue(state.is_original);self.assertTrue(state.locked)
        state.set_height(125);self.assertEqual((state.width,state.height),(125,125))
        self.assertEqual(state.pixel_size(),(500,250))

    def test_input_ranges_and_minimum_output_are_applied_before_allocating_an_image(self):
        state=ImageResizeState(1,2)
        state.set_width(100000);self.assertEqual(state.width,99999)
        state.set_height(0);self.assertEqual(state.height,1)
        state.set_percent(True);self.assertEqual(state.width,1000)
        state.set_width(1);state.set_height(1);self.assertEqual(state.pixel_size(),(1,1))
        state.restore_original();self.assertTrue(state.is_original)
        state.set_percent(False);self.assertEqual(state.pixel_size(),(1,2))
        for invalid in (False,1.5,'10',None):
            with self.assertRaises(ValueError):state.set_width(invalid)
        with self.assertRaises(ValueError):ImageResizeState(0,1)
